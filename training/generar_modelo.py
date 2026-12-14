"""Entrena un modelo neuronal compacto (TinyML int8) en español y genera modelo_es.h.

Arquitectura:
  - Vocabulario limpio de 5,000 palabras en español (wordfreq + filtrado con Tatoeba).
  - Red neuronal probabilística de lenguaje (NPLM) con ventana de 3 palabras de contexto:
      [e(w_{t-3}), e(w_{t-2}), e(w_{t-1})] (192)
        -> Linear(192, 192) -> LayerNorm -> SiLU
        -> Linear(192, 64)  -> LayerNorm
        -> Proyección de salida con embeddings compartidos (weight tying) + sesgo.
  - Cuantización simétrica por fila a int8 para inferencia rápida en la ESP32-S3.
"""
import argparse
import bz2
from collections import Counter
import hashlib
import math
from pathlib import Path
import random
import re
import time
import unicodedata
from urllib.request import urlretrieve

import numpy as np
import torch
import torch.nn as nn
import torch.nn.functional as F
from wordfreq import top_n_list, word_frequency

CORPUS_URL = (
    "https://downloads.tatoeba.org/exports/per_language/spa/"
    "spa_sentences_detailed.tsv.bz2"
)
RAIZ = Path(__file__).resolve().parents[1]
VOCABULARIO = 5000
CONTEXTO = 3
DIM_EMB = 64
DIM_OCULTA = 192
PALABRA = re.compile(r"[a-záéíóúüñ]+")
TOKEN = re.compile(r"[^\W\d_]+|\d+|[.!?…;:]", re.UNICODE)
FINES = ".!?…;:"

# Nombres propios artificialmente sobrerrepresentados en las oraciones de prueba de Tatoeba.
NOMBRES_TATOEBA = {
    "tom", "mary", "sami", "layla", "boston", "john", "jane", "mike", "bob",
    "bill", "jim", "jack", "kate", "ken", "dan", "sam", "alice", "susan",
    "peter", "paul", "nick", "mark", "lisa", "ann", "anne", "joe", "steve",
    "chris", "dave", "fred", "george", "henry", "jeff", "kevin", "lucy",
    "maria", "maría",  # Opcional: dejamos maría fuera de la lista de borrado abajo.
}
# Conservamos nombres comunes en español; solo excluimos los de relleno anglosajón de Tatoeba.
NOMBRES_TATOEBA -= {"maria", "maría"}

# Quitar tildes vocales pero conservar la ñ (es una letra distinta en español).
MAPA_TILDES = str.maketrans("áéíóúü", "aeiouu")


def quitar_tildes(palabra: str) -> str:
    return palabra.translate(MAPA_TILDES)


def leer_oraciones_tatoeba(ruta: Path):
    """Lee oraciones españolas de Tatoeba filtrando el sesgo de frases con Tom/Mary."""
    abrir = bz2.open if ruta.suffix == ".bz2" else open
    oraciones = []
    totales_spa = 0
    conteo_tatoeba = Counter()

    with abrir(ruta, "rt", encoding="utf-8") as corpus:
        for linea in corpus:
            campos = linea.rstrip("\r\n").split("\t", 3)
            if len(campos) < 3 or campos[1] != "spa":
                continue
            totales_spa += 1
            texto = unicodedata.normalize("NFC", campos[2].lower())
            tokens = TOKEN.findall(texto)
            if not tokens:
                continue
            # Descartar oraciones artificiales de Tatoeba centradas en Tom/Mary/Sami/Boston.
            if any(t in NOMBRES_TATOEBA for t in tokens):
                continue
            oraciones.append(tokens)
            for t in tokens:
                if PALABRA.fullmatch(t):
                    conteo_tatoeba[t] += 1

    if not oraciones:
        raise ValueError("El corpus no contiene oraciones spa aprovechables.")
    return oraciones, totales_spa, conteo_tatoeba


def construir_vocabulario(conteo_tatoeba: Counter):
    """Construye un vocabulario español limpio sin anglicismos ni errores sin tilde."""
    # Agrupar por forma sin tilde para detectar duplicados mal escritos (p. ej. dias vs días).
    por_base = {}
    for palabra, cnt in conteo_tatoeba.items():
        base = quitar_tildes(palabra)
        por_base.setdefault(base, []).append((palabra, cnt))

    palabras = {}
    candidatas = top_n_list("es", VOCABULARIO * 4, wordlist="large")

    for original in candidatas:
        w = unicodedata.normalize("NFC", original.lower())
        if not PALABRA.fullmatch(w) or len(w.encode("utf-8")) > 40:
            continue
        if w in NOMBRES_TATOEBA:
            continue

        cnt_tat = conteo_tatoeba.get(w, 0)
        freq_es = word_frequency(w, "es", wordlist="large")
        freq_en = word_frequency(w, "en", wordlist="large")

        # 1) Eliminar anglicismos filtrados en wordfreq (the, and, of, to, for, you, is, etc.)
        # Si aparece mucho más en inglés que en español y casi no existe en Tatoeba español, fuera.
        if freq_en > freq_es * 3.0 and cnt_tat < 80:
            continue
        if freq_en > freq_es * 1.5 and cnt_tat < 15:
            continue
        # Exigir presencia mínima en español real (Tatoeba) salvo palabras muy frecuentes en español puro.
        if cnt_tat == 0 and freq_en > 0:
            continue

        # 2) Eliminar variantes sin tilde que son errores ortográficos en web/redes (p. ej. "dias", "tambien"),
        # conservando pares legítimos del español donde ambas formas se usan (esta/está, el/él, si/sí, solo/sólo, mas/más).
        base = quitar_tildes(w)
        if w == base and base in por_base:
            variantes = por_base[base]
            mejor_acentuada = max(
                (c for v, c in variantes if v != base),
                default=0,
            )
            if mejor_acentuada >= 15 and mejor_acentuada > max(cnt_tat, 1) * 15:
                continue

        palabras.setdefault(w, len(palabras))
        if len(palabras) == VOCABULARIO:
            return palabras

    raise ValueError(f"El vocabulario obtenido es demasiado pequeño ({len(palabras)}).")


def extraer_muestras(oraciones, palabras):
    """Convierte oraciones en tensores (contexto[N, 3], objetivo[N]) con división train/val/test."""
    id_bos = len(palabras)
    id_unk = len(palabras) + 1

    # Mezcla determinista por oración para evitar fuga entre train y test.
    rng = random.Random(42)
    indices = list(range(len(oraciones)))
    rng.shuffle(indices)

    n = len(indices)
    corte_train = int(n * 0.92)
    corte_val = int(n * 0.96)

    def construir_split(subindices):
        xs = []
        ys = []
        for idx in subindices:
            ctx = [id_bos] * CONTEXTO
            for token in oraciones[idx]:
                if token in FINES:
                    ctx = [id_bos] * CONTEXTO
                    continue
                if token.isdigit():
                    ctx = [id_bos] * CONTEXTO
                    continue
                actual = palabras.get(token)
                if actual is not None:
                    xs.append((ctx[0], ctx[1], ctx[2]))
                    ys.append(actual)
                    ctx = [ctx[1], ctx[2], actual]
                else:
                    ctx = [ctx[1], ctx[2], id_unk]
        return (
            np.array(xs, dtype=np.int32),
            np.array(ys, dtype=np.int32),
        )

    train = construir_split(indices[:corte_train])
    val = construir_split(indices[corte_train:corte_val])
    test = construir_split(indices[corte_val:])
    return train, val, test


class ModeloLenguajeTiny(nn.Module):
    """Red neuronal probabilística con embeddings compartidos (weight tying)."""

    def __init__(self, vocab: int, dim_emb: int, dim_oculta: int, contexto: int):
        super().__init__()
        self.vocab = vocab
        self.dim_emb = dim_emb
        self.contexto = contexto
        self.emb = nn.Embedding(vocab + 2, dim_emb)
        self.fc1 = nn.Linear(contexto * dim_emb, dim_oculta)
        self.ln1 = nn.LayerNorm(dim_oculta)
        self.drop = nn.Dropout(0.15)
        self.fc2 = nn.Linear(dim_oculta, dim_emb)
        self.ln2 = nn.LayerNorm(dim_emb)
        self.b_salida = nn.Parameter(torch.zeros(vocab))

        nn.init.normal_(self.emb.weight, mean=0.0, std=0.1)

    def codificar(self, x: torch.Tensor) -> torch.Tensor:
        e = self.emb(x).reshape(x.size(0), self.contexto * self.dim_emb)
        h = F.silu(self.ln1(self.fc1(e)))
        h = self.drop(h)
        h = self.ln2(self.fc2(h))
        return h

    def forward(self, x: torch.Tensor) -> torch.Tensor:
        h = self.codificar(x)
        # Weight tying: la matriz de salida reutiliza los embeddings de las VOCAB palabras.
        return F.linear(h, self.emb.weight[:self.vocab], self.b_salida)


def cuantizar_por_fila(matriz: np.ndarray):
    """Cuantización simétrica int8 por fila: real ≈ q * escala."""
    max_abs = np.max(np.abs(matriz), axis=1)
    escalas = np.where(max_abs > 1e-8, max_abs / 127.0, 1.0).astype(np.float32)
    q = np.clip(np.rint(matriz / escalas[:, None]), -127, 127).astype(np.int8)
    return q, escalas


def evaluar(modelo, x_np, y_np, batch_size=2048, cuantizado=False):
    """Calcula pérdida, perplejidad, Top-1 y Top-3 en float32 o simulando int8."""
    modelo.eval()
    total_loss = 0.0
    top1 = 0
    top3 = 0
    n = len(y_np)

    if cuantizado:
        with torch.no_grad():
            emb_q, emb_s = cuantizar_por_fila(modelo.emb.weight.detach().cpu().numpy())
            w1_q, w1_s = cuantizar_por_fila(modelo.fc1.weight.detach().cpu().numpy())
            w2_q, w2_s = cuantizar_por_fila(modelo.fc2.weight.detach().cpu().numpy())
            emb_deq = torch.from_numpy(emb_q.astype(np.float32) * emb_s[:, None])
            w1_deq = torch.from_numpy(w1_q.astype(np.float32) * w1_s[:, None])
            w2_deq = torch.from_numpy(w2_q.astype(np.float32) * w2_s[:, None])
            b1 = modelo.fc1.bias.detach().cpu()
            b2 = modelo.fc2.bias.detach().cpu()
            ln1_w, ln1_b = modelo.ln1.weight.detach().cpu(), modelo.ln1.bias.detach().cpu()
            ln2_w, ln2_b = modelo.ln2.weight.detach().cpu(), modelo.ln2.bias.detach().cpu()
            b_out = modelo.b_salida.detach().cpu()

    with torch.no_grad():
        for i in range(0, n, batch_size):
            xb = torch.from_numpy(x_np[i:i + batch_size].astype(np.int64))
            yb = torch.from_numpy(y_np[i:i + batch_size].astype(np.int64))
            if not cuantizado:
                logits = modelo(xb)
            else:
                e = emb_deq[xb].reshape(xb.size(0), -1)
                h = F.linear(e, w1_deq, b1)
                h = F.layer_norm(h, (h.size(-1),), ln1_w, ln1_b)
                h = F.silu(h)
                h = F.linear(h, w2_deq, b2)
                h = F.layer_norm(h, (h.size(-1),), ln2_w, ln2_b)
                # Simula también la cuantización dinámica int16/int8 de h2 usada en C++.
                h_max = h.abs().amax(dim=1, keepdim=True).clamp_min(1e-6)
                h_s = h_max / 127.0
                h_q = torch.clamp(torch.round(h / h_s), -127, 127)
                logits = F.linear(h_q * h_s, emb_deq[:modelo.vocab], b_out)

            loss = F.cross_entropy(logits, yb, reduction="sum")
            total_loss += float(loss.item())
            preds3 = logits.topk(3, dim=1).indices
            top1 += int((preds3[:, 0] == yb).sum().item())
            top3 += int((preds3 == yb.unsqueeze(1)).any(dim=1).sum().item())

    avg_loss = total_loss / n
    return {
        "loss": avg_loss,
        "ppl": math.exp(min(avg_loss, 20.0)),
        "top1": 100.0 * top1 / n,
        "top3": 100.0 * top3 / n,
    }


def entrenar_red(train, val, vocab, epocas=8, batch_size=1024, lr=3e-3):
    torch.manual_seed(42)
    np.random.seed(42)
    hilos = max(1, (torch.get_num_threads() or 4))
    torch.set_num_threads(hilos)

    x_tr, y_tr = train
    x_va, y_va = val
    n_tr = len(y_tr)

    modelo = ModeloLenguajeTiny(vocab, DIM_EMB, DIM_OCULTA, CONTEXTO)
    optimizador = torch.optim.AdamW(modelo.parameters(), lr=lr, weight_decay=1e-4)
    pasos_totales = epocas * math.ceil(n_tr / batch_size)
    scheduler = torch.optim.lr_scheduler.CosineAnnealingLR(
        optimizador, T_max=pasos_totales, eta_min=lr * 0.05
    )

    mejor_val_loss = float("inf")
    mejor_estado = None

    print(
        f"Entrenando NPLM ({sum(p.numel() for p in modelo.parameters()):,} parámetros) "
        f"con {n_tr:,} ejemplos de entrenamiento y {len(y_va):,} de validación "
        f"({hilos} hilos CPU)...",
        flush=True,
    )

    id_unk = vocab + 1
    rng = np.random.default_rng(42)

    for epoca in range(1, epocas + 1):
        t0 = time.time()
        modelo.train()
        perm = rng.permutation(n_tr)
        loss_acum = 0.0
        vistos = 0

        for i in range(0, n_tr, batch_size):
            idx = perm[i:i + batch_size]
            xb_np = x_tr[idx].copy()
            # Leve dropout en la palabra más lejana del contexto (4%) para robustez ante OOV.
            mascara = rng.random(len(idx)) < 0.04
            xb_np[mascara, 0] = id_unk

            xb = torch.from_numpy(xb_np.astype(np.int64))
            yb = torch.from_numpy(y_tr[idx].astype(np.int64))

            optimizador.zero_grad(set_to_none=True)
            logits = modelo(xb)
            loss = F.cross_entropy(logits, yb)
            loss.backward()
            torch.nn.utils.clip_grad_norm_(modelo.parameters(), 2.0)
            optimizador.step()
            scheduler.step()

            loss_acum += float(loss.item()) * len(idx)
            vistos += len(idx)

        metricas_val = evaluar(modelo, x_va, y_va)
        dt = time.time() - t0
        print(
            f"  Época {epoca:2d}/{epocas} ({dt:5.1f}s) | "
            f"train_loss={loss_acum / vistos:.4f} | "
            f"val_loss={metricas_val['loss']:.4f} | "
            f"val_ppl={metricas_val['ppl']:.2f} | "
            f"val_top1={metricas_val['top1']:.2f}% | "
            f"val_top3={metricas_val['top3']:.2f}%",
            flush=True,
        )
        if metricas_val["loss"] < mejor_val_loss:
            mejor_val_loss = metricas_val["loss"]
            mejor_estado = {k: v.detach().cpu().clone() for k, v in modelo.state_dict().items()}

    if mejor_estado is not None:
        modelo.load_state_dict(mejor_estado)
    return modelo


def formatear_enteros(arr: np.ndarray, ancho=32) -> str:
    plano = arr.reshape(-1).tolist()
    return "\n".join(
        "    " + ",".join(map(str, plano[i:i + ancho])) + ","
        for i in range(0, len(plano), ancho)
    )


def formatear_floats(arr: np.ndarray, ancho=8) -> str:
    plano = arr.reshape(-1).tolist()
    return "\n".join(
        "    " + ", ".join(f"{v:.6g}f" for v in plano[i:i + ancho]) + ","
        for i in range(0, len(plano), ancho)
    )


def exportar(destino: Path, palabras: dict, modelo: ModeloLenguajeTiny,
             usadas: int, totales_spa: int, huella: str,
             metricas_f32: dict, metricas_i8: dict):
    emb_q, emb_s = cuantizar_por_fila(modelo.emb.weight.detach().cpu().numpy())
    w1_q, w1_s = cuantizar_por_fila(modelo.fc1.weight.detach().cpu().numpy())
    w2_q, w2_s = cuantizar_por_fila(modelo.fc2.weight.detach().cpu().numpy())

    b1 = modelo.fc1.bias.detach().cpu().numpy().astype(np.float32)
    ln1_g = modelo.ln1.weight.detach().cpu().numpy().astype(np.float32)
    ln1_b = modelo.ln1.bias.detach().cpu().numpy().astype(np.float32)
    b2 = modelo.fc2.bias.detach().cpu().numpy().astype(np.float32)
    ln2_g = modelo.ln2.weight.detach().cpu().numpy().astype(np.float32)
    ln2_b = modelo.ln2.bias.detach().cpu().numpy().astype(np.float32)
    b_salida = modelo.b_salida.detach().cpu().numpy().astype(np.float32)

    lexicon = "\n".join(f'    "{palabra}",' for palabra in palabras)

    contenido = (
        "// Generado por datos/generar_modelo.py. No editar a mano.\n"
        "// Modelo neuronal TinyML (NPLM 3-grama, weight-tied, cuantizado int8 por fila).\n"
        "// Datos: wordfreq 3.1.1 filtrado y oraciones spa limpias de Tatoeba. Ver FUENTES.md.\n"
        f"// Oraciones usadas: {usadas} de {totales_spa} spa; SHA-256 del corpus: {huella}\n"
        f"// Test float32 -> ppl={metricas_f32['ppl']:.2f}, top1={metricas_f32['top1']:.2f}%, top3={metricas_f32['top3']:.2f}%\n"
        f"// Test int8    -> ppl={metricas_i8['ppl']:.2f}, top1={metricas_i8['top1']:.2f}%, top3={metricas_i8['top3']:.2f}%\n"
        "#pragma once\n"
        "#include <stdint.h>\n\n"
        "namespace modelo_es {\n"
        f"constexpr uint16_t TOTAL = {len(palabras)};\n"
        "constexpr uint16_t ID_BOS = TOTAL;\n"
        "constexpr uint16_t ID_UNK = TOTAL + 1;\n"
        "constexpr uint16_t EMB_TOTAL = TOTAL + 2;\n"
        f"constexpr uint8_t CONTEXTO = {CONTEXTO};\n"
        f"constexpr uint8_t DIM_EMB = {DIM_EMB};\n"
        f"constexpr uint8_t DIM_OCULTA = {DIM_OCULTA};\n\n"
        f"static const char* const PALABRAS[TOTAL] = {{\n{lexicon}\n}};\n\n"
        f"static const int8_t EMB[EMB_TOTAL * DIM_EMB] = {{\n{formatear_enteros(emb_q)}\n}};\n\n"
        f"static const float ESCALA_EMB[EMB_TOTAL] = {{\n{formatear_floats(emb_s)}\n}};\n\n"
        f"static const int8_t W1[DIM_OCULTA * (CONTEXTO * DIM_EMB)] = {{\n{formatear_enteros(w1_q)}\n}};\n\n"
        f"static const float ESCALA_W1[DIM_OCULTA] = {{\n{formatear_floats(w1_s)}\n}};\n\n"
        f"static const float B1[DIM_OCULTA] = {{\n{formatear_floats(b1)}\n}};\n\n"
        f"static const float LN1_G[DIM_OCULTA] = {{\n{formatear_floats(ln1_g)}\n}};\n\n"
        f"static const float LN1_B[DIM_OCULTA] = {{\n{formatear_floats(ln1_b)}\n}};\n\n"
        f"static const int8_t W2[DIM_EMB * DIM_OCULTA] = {{\n{formatear_enteros(w2_q)}\n}};\n\n"
        f"static const float ESCALA_W2[DIM_EMB] = {{\n{formatear_floats(w2_s)}\n}};\n\n"
        f"static const float B2[DIM_EMB] = {{\n{formatear_floats(b2)}\n}};\n\n"
        f"static const float LN2_G[DIM_EMB] = {{\n{formatear_floats(ln2_g)}\n}};\n\n"
        f"static const float LN2_B[DIM_EMB] = {{\n{formatear_floats(ln2_b)}\n}};\n\n"
        f"static const float B_SALIDA[TOTAL] = {{\n{formatear_floats(b_salida)}\n}};\n"
        "}  // namespace modelo_es\n"
    )
    destino.write_text(contenido, encoding="utf-8")

    bytes_pesos = (
        emb_q.nbytes + emb_s.nbytes + w1_q.nbytes + w1_s.nbytes + b1.nbytes
        + ln1_g.nbytes + ln1_b.nbytes + w2_q.nbytes + w2_s.nbytes + b2.nbytes
        + ln2_g.nbytes + ln2_b.nbytes + b_salida.nbytes
    )
    print(
        f"\nExportado: {destino}\n"
        f"Oraciones limpias: {usadas:,} / {totales_spa:,} | Vocabulario: {len(palabras):,}\n"
        f"Pesos cuantizados en Flash: {bytes_pesos / 1024:.1f} KB (+ ~62 KB vocabulario)\n"
        f"Test float32: ppl={metricas_f32['ppl']:.2f}, top1={metricas_f32['top1']:.2f}%, top3={metricas_f32['top3']:.2f}%\n"
        f"Test int8:    ppl={metricas_i8['ppl']:.2f}, top1={metricas_i8['top1']:.2f}%, top3={metricas_i8['top3']:.2f}%\n"
        f"SHA-256: {huella}"
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--corpus", type=Path, help="TSV español de Tatoeba, con o sin .bz2.")
    parser.add_argument("--salida", type=Path, default=RAIZ / "firmware" / "BinaryGlove" / "modelo_es.h")
    parser.add_argument("--epocas", type=int, default=8)
    parser.add_argument("--batch", type=int, default=1024)
    parser.add_argument("--lr", type=float, default=3e-3)
    args = parser.parse_args()

    ruta = args.corpus
    if ruta is None:
        ruta = Path(__file__).parent / "spa_sentences_detailed.tsv.bz2"
        if not ruta.exists():
            print(f"Descargando {CORPUS_URL}", flush=True)
            temporal = ruta.with_suffix(".part")
            urlretrieve(CORPUS_URL, temporal)
            temporal.replace(ruta)

    huella = hashlib.sha256(ruta.read_bytes()).hexdigest()
    print("Leyendo y limpiando Tatoeba...", flush=True)
    oraciones, totales_spa, conteo_tatoeba = leer_oraciones_tatoeba(ruta)
    print(f"Oraciones spa totales: {totales_spa:,} -> limpias (sin Tom/Mary): {len(oraciones):,}", flush=True)

    palabras = construir_vocabulario(conteo_tatoeba)
    print(f"Vocabulario limpio: {len(palabras):,} palabras. Primeras 15: {list(palabras)[:15]}", flush=True)

    train, val, test = extraer_muestras(oraciones, palabras)
    modelo = entrenar_red(train, val, len(palabras), epocas=args.epocas, batch_size=args.batch, lr=args.lr)

    metricas_f32 = evaluar(modelo, test[0], test[1], cuantizado=False)
    metricas_i8 = evaluar(modelo, test[0], test[1], cuantizado=True)
    exportar(args.salida, palabras, modelo, len(oraciones), totales_spa, huella, metricas_f32, metricas_i8)


if __name__ == "__main__":
    main()
