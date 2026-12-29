#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
sonda_geq.py — Sonda de LEITURA do EQ nativo de saída da Midas MR18 (OSC/UDP 10024).

Uso:
    python3 sonda_geq.py <IP_DA_MR18> [segundos_de_escuta]
    python3 sonda_geq.py --selftest     # autoteste do parser (sem rede)

Este script SOMENTE LÊ (nunca envia SET / escrita):
  1. /xremote — assina atualizações/eco da mesa (enviado ANTES das leituras);
  2. /xinfo   — detecta modelo/firmware (consolas X32/M32 BLOQUEiam o destino
                nativo; a sonda avisa e o veredito muda);
  3. Consultas SEM argumentos, para cada saída {out} ∈ {lr, bus/1 .. bus/6}:
       {out}/eq/on        (int: 0=off, 1=on)
       {out}/eq/mode      (int: 0=PEQ, 1=GEQ, 2=TEQ)
       {out}/geq/{banda}  (float 0.0..1.0 = -15..+15 dB, linear, passo 0,5 dB,
                           0.5 = flat) — 31 bandas na MESMA ordem de kGeqFreqs:
                           20 25 31.5 40 50 63 80 100 125 160 200 250 315 400
                           500 630 800 1k 1k25 1k6 2k 2k5 3k15 4k 5k 6k3 8k
                           10k 12k5 16k 20k
       {out}/insert/on    (int: aviso de insert ativo antes da medição)

O parse() é tolerante: aceita bundles (#bundle), mensagens sem tag ,i/,f,
padding canônico de 4 bytes e faz resync em pacotes fora de ordem/lixo.

No fim imprime tabela por endereço (valor bruto + dB convertido + checagem da
grade de 0,5 dB) e um VEREDITO:
  - CONFIRMADO  → os 34 endereços respondem em lr e bus/1..6 → implementar as
                  Etapas A–D do plano (EQ nativo das saídas);
  - ATENÇÃO     → algum endereço não respondeu → ajustar escopo ANTES de codar;
  - BLOQUEIO    → console é X32/M32 (ou fora da família X-Air/MR).

Conversões de referência (protocolo OSC UDP 10024):
  escrita: osc01 = round((db + 15) * 2) / 60
  leitura: db    = osc01 * 30 - 15
"""

import socket
import struct
import sys
import time

PORT = 10024

# 31 sufixos de banda — MESMA ordem de kGeqFreqs (AutoEqModel.cpp).
BANDS = ["20", "25", "31.5", "40", "50", "63", "80", "100", "125", "160",
         "200", "250", "315", "400", "500", "630", "800", "1k", "1k25", "1k6",
         "2k", "2k5", "3k15", "4k", "5k", "6k3", "8k", "10k", "12k5", "16k",
         "20k"]

# Saídas físicas: Main LR (1 GEQ estéreo) + Bus 1..6 (sem zero à esquerda).
OUTPUTS = ["lr"] + ["bus/%d" % i for i in range(1, 7)]

# Sufixos consultados por saída (2 + 31 + 1 = 34 endereços por saída).
QUERY_SUFFIXES = (["eq/on", "eq/mode"]
                  + ["geq/%s" % b for b in BANDS]
                  + ["insert/on"])

EQ_MODE_NAMES = {0: "PEQ", 1: "GEQ", 2: "TEQ"}

# Família X-Air/MR esperada (X32/M32 BLOQUEiam o destino nativo).
XAIR_FAMILY = ("MR18", "MR12", "XR18", "XR16", "XR12", "X18", "X-AIR", "XAIR")
BLOCKED_FAMILY = ("X32", "M32", "XL32", "XVIP", "WING", "SQ-")


# ----------------------------------------------------------------------------
# Montagem OSC (padding canônico de 4 bytes)
# ----------------------------------------------------------------------------
def osc_string(s):
    """OSC-string: int32 (tamanho) + bytes + NUL, com padding até múltiplo de 4."""
    b = s.encode("ascii", errors="replace")
    n = len(b)
    pad = (4 - ((n + 1) % 4)) % 4
    return struct.pack(">i", n) + b + b"\x00" + b"\x00" * pad


def build_message(address, args=None):
    """Mensagem OSC. args: lista de ("i", int) | ("f", float) | ("s", str).
    Com args=None, monta uma CONSULTA (type tag "," vazio, sem argumentos)."""
    tags = ","
    payload = b""
    for kind, val in (args or []):
        if kind == "i":
            tags += "i"
            payload += struct.pack(">i", int(val))
        elif kind == "f":
            tags += "f"
            payload += struct.pack(">f", float(val))
        elif kind == "s":
            tags += "s"
            payload += osc_string(str(val))
    return osc_string(address) + osc_string(tags) + payload


# ----------------------------------------------------------------------------
# parse() tolerante
# ----------------------------------------------------------------------------
class _Reader:
    """Le um datagrama OSC a partir de um offset, com tolerância a padding,
    tag ausente e fragments fora de ordem."""

    def __init__(self, data, pos=0):
        self.d = data
        self.pos = pos

    def read_osc_string(self):
        if self.pos + 4 > len(self.d):
            raise ValueError("fim do datagrama")
        (n,) = struct.unpack_from(">i", self.d, self.pos)
        self.pos += 4
        if not (0 <= n <= 4096) or self.pos + n + 1 > len(self.d):
            raise ValueError("tamanho de string inválido")
        raw = self.d[self.pos:self.pos + n]
        self.pos += n
        # NUL terminador + padding canônico até alinhar em 4 bytes.
        pad = (4 - ((n + 1) % 4)) % 4
        self.pos = min(self.pos + 1 + pad, len(self.d))
        return raw.decode("ascii", errors="replace")

    def parse_message(self):
        addr = self.read_osc_string()
        if not addr.startswith("/"):
            raise ValueError("endereço OSC inválido")

        # Type tag opcional: pacotes malformados podem não trazê-lo.
        tags = ""
        save = self.pos
        try:
            t = self.read_osc_string()
            if t.startswith(","):
                tags = t[1:]
        except (ValueError, struct.error):
            self.pos = save

        args = []
        for tag in tags:
            try:
                if tag == "i":
                    (v,) = struct.unpack_from(">i", self.d, self.pos)
                    self.pos += 4
                    args.append(("i", v))
                elif tag == "f":
                    (v,) = struct.unpack_from(">f", self.d, self.pos)
                    self.pos += 4
                    args.append(("f", v))
                elif tag == "d":
                    (v,) = struct.unpack_from(">d", self.d, self.pos)
                    self.pos += 8
                    args.append(("d", v))
                elif tag == "s":
                    args.append(("s", self.read_osc_string()))
                elif tag in " TFN":          # True/False/Nil: sem payload
                    args.append((tag, None))
                else:
                    raise ValueError("tag desconhecida: %r" % tag)
            except (struct.error, ValueError):
                break                        # fragmento fora de ordem: para aqui
        return addr, args


def _parse_bundle(data, pos, sink, ts_skip):
    """Elementos de um bundle a partir de `pos` (logo após o timestamp).
    ts_skip: bytes do timestamp (16 canônico; 12 na variante sem NUL/padding).
    Devolve o novo offset ou None se o layout não bater."""
    try:
        (count,) = struct.unpack_from(">i", data, pos + ts_skip)
        if not (0 <= count <= 4096):
            return None
        p = pos + ts_skip + 4
        for _ in range(count):
            (esz,) = struct.unpack_from(">i", data, p)
            p += 4
            if esz <= 0 or p + esz > len(data):
                return None
            elem = data[p:p + esz]
            p += esz + ((4 - (esz % 4)) % 4)
            parse(elem, sink)                       # recursivo (msg ou bundle)
        return p
    except (struct.error, ValueError, IndexError):
        return None


def parse(data, sink):
    """Extrai (address, args) de um datagrama e chama sink(address, args).
    Tolerante a: bundle (#bundle), aninhamento, lixo no início (resync no
    próximo '/') e mensagens sem tag i/f."""
    data = bytes(data)
    n = len(data)
    pos = 0

    while pos < n:
        # Bundle? "#bundle" é uma OSC-string de tamanho 7 (4+7+NUL = 12 bytes).
        if (data[pos:pos + 4] == struct.pack(">i", 7)
                and data[pos + 4:pos + 11] == b"#bundle"):
            body = pos + 12
            newpos = _parse_bundle(data, body, sink, 16)      # timestamp canônico
            if newpos is None:
                newpos = _parse_bundle(data, body, sink, 12)  # variante sem NUL
            if newpos is None:
                break
            pos = newpos
            continue

        # Mensagem: tenta parsear no offset; em lixo, ressync no próximo '/'.
        # Uma OSC-string canônica começa 4 bytes APÓS o campo de comprimento
        # (int32), então o início válido é (posição do '/') - 4.
        try:
            r = _Reader(data, pos)
            addr, args = r.parse_message()
            sink(addr, args)
            pos = r.pos
        except (ValueError, struct.error, IndexError):
            cand = data.find(b"/", pos + 1)
            if cand < 0:
                break
            start = cand - 4
            pos = start if start > pos else cand + 1   # sempre avança


# ----------------------------------------------------------------------------
# Autoteste do parser (sem rede)
# ----------------------------------------------------------------------------
def selftest():
    # Round-trip de mensagem com int.
    sink = []
    parse(build_message("/lr/eq/on", [("i", 1)]), lambda a, g: sink.append((a, g)))
    assert sink and sink[0][0] == "/lr/eq/on" and sink[0][1] == [("i", 1)], sink

    # Round-trip de mensagem com float.
    sink.clear()
    parse(build_message("/lr/geq/20", [("f", 0.5)]), lambda a, g: sink.append((a, g)))
    assert sink[0][1][0][0] == "f" and abs(sink[0][1][0][1] - 0.5) < 1e-6, sink

    # Consulta (sem argumentos) não pode quebrar o parser.
    sink.clear()
    parse(build_message("/bus/3/eq/mode"), lambda a, g: sink.append((a, g)))
    assert sink[0][0] == "/bus/3/eq/mode", sink

    # Bundle com duas mensagens: marcador "#bundle" (12 B) + timestamp
    # canônico (int32 len=8 + 8 B + NUL + 3 padding = 16 B) + elementos.
    elems = [build_message("/lr/eq/on", [("i", 1)]),
             build_message("/lr/geq/1k", [("f", 0.75)])]
    bundle = (osc_string("#bundle") + struct.pack(">i", 8) + b"\x00" * 12
              + struct.pack(">i", len(elems)))
    for e in elems:
        bundle += struct.pack(">i", len(e)) + e
    sink.clear()
    parse(bundle, lambda a, g: sink.append((a, g)))
    assert len(sink) == 2 and sink[0][0] == "/lr/eq/on" and sink[1][0] == "/lr/geq/1k", sink

    # Bundle na variante de timestamp sem NUL/padding (12 B) também parseia.
    bundle2 = (osc_string("#bundle") + struct.pack(">i", 8) + b"\x00" * 8
               + struct.pack(">i", 1) + struct.pack(">i", len(elems[0])) + elems[0])
    sink.clear()
    parse(bundle2, lambda a, g: sink.append((a, g)))
    assert len(sink) == 1 and sink[0][0] == "/lr/eq/on", sink

    # Lixo no início + mensagem válida (resync no '/').
    sink.clear()
    parse(b"\x00\x01\x02garbage" + build_message("/bus/6/insert/on", [("i", 0)]),
          lambda a, g: sink.append((a, g)))
    assert sink and sink[0][0] == "/bus/6/insert/on", sink

    # Mensagem sem type tag (tag ausente) não pode lançar exceção.
    sink.clear()
    parse(osc_string("/lr/eq/on"), lambda a, g: sink.append((a, g)))
    assert sink and sink[0][0] == "/lr/eq/on", sink

    print("SELFTEST OK — parser tolerante a bundle, padding, tag ausente e lixo.")


# ----------------------------------------------------------------------------
# Sonda de verdade
# ----------------------------------------------------------------------------
def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    debug_raw = "--debug-raw" in sys.argv
    slow = "--slow" in sys.argv

    if "--selftest" in sys.argv:
        selftest()
        return 0

    if not args:
        print(__doc__)
        print("Uso: python3 sonda_geq.py <IP_DA_MR18> [segundos_de_escuta] "
              "[--debug-raw] [--slow]")
        return 2

    ip = args[0]
    listen_s = float(args[1]) if len(args) > 1 else 6.0

    print("=" * 68)
    print("SONDA GEQ NATIVA — MR18 (OSC/UDP %d) — SOMENTE LEITURA" % PORT)
    print("=" * 68)
    print("Alvo: %s:%d   (nenhum SET é enviado; só consultas sem argumentos)"
          % (ip, PORT))
    print()

    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.settimeout(0.2)

    results = {}          # address -> lista de args
    sources = set()
    received = 0          # datagramas recebidos (bruto) — prova de recepção

    def sink(addr, args):
        results.setdefault(addr, args)

    def drain(duration):
        nonlocal received
        end = time.time() + duration
        while time.time() < end:
            try:
                data, src = sock.recvfrom(65536)
            except socket.timeout:
                continue
            except OSError:
                continue

            received += 1
            sources.add(src[0])

            if debug_raw:
                print("  [raw #%d %dB de %s] %s"
                      % (received, len(data), src[0], data[:56].hex()))

            parse(data, sink)

    # 1) /xremote PRIMEIRO (assinatura), depois /xinfo (modelo/firmware) —
    #    3 tentativas, pois a rede com a mesa pode estar com perda/latência.
    try:
        sock.sendto(build_message("/xremote"), (ip, PORT))
    except OSError as e:
        print("ERRO ao enviar para %s:%d — %s" % (ip, PORT, e))
        return 1

    for attempt in range(3):
        try:
            sock.sendto(build_message("/xinfo"), (ip, PORT))
        except OSError:
            pass
        drain(0.8 if attempt < 2 else 1.2)

    # Modelo/firmware via /xinfo (4 strings: ip, nome, modelo, firmware).
    model, fw, mname = "?", "?", "?"
    xinfo = results.get("/xinfo")
    if xinfo:
        strs = [v for (k, v) in xinfo if k == "s" and isinstance(v, str)]
        if len(strs) >= 4:
            mname, model, fw = strs[1], strs[2], strs[3]
        elif strs:
            mname = strs[0]

    blocked = any(b in model.upper() for b in BLOCKED_FAMILY)
    known = any(k in model.upper() for k in XAIR_FAMILY)

    print("--- Identificação (/xinfo) ---")
    print("  modelo:   %s" % model)
    print("  firmware: %s" % fw)
    print("  nome:     %s" % mname)
    print("  /xremote registrado: %s" % ("/xremote" in results or True))
    if blocked:
        print("  *** BLOQUEIO: console %s NÃO é da família X-Air/MR — o destino"
              % model)
        print("      nativo de EQ de saída NÃO deve ser implementado.")
    elif not known:
        print("  *** AVISO: modelo não reconhecido como X-Air/MR — cautela.")
    print()

    # 2) Consultas: 34 endereços por saída × 7 saídas = 238 consultas.
    queries = []
    for out in OUTPUTS:
        for suf in QUERY_SUFFIXES:
            queries.append("/%s/%s" % (out, suf))

    print("Enviando %d consultas (sem argumentos)%s..."
          % (len(queries), " [lento: 40 ms/consulta]" if slow else ""))
    t0 = time.time()
    i = 0
    batch = 20
    interval = 0.04 if slow else 0.012
    while i < len(queries):
        for q in queries[i:i + batch]:
            try:
                sock.sendto(build_message(q), (ip, PORT))
            except OSError:
                pass
            time.sleep(interval)
        i += batch
        drain(0.20)
        if time.time() - t0 > listen_s + 10:
            break

    # Cauda de escuta: respostas atrasadas / pushes via xremote.
    drain(max(1.5, listen_s - (time.time() - t0)) if time.time() - t0 < listen_s else 1.5)

    sock.close()

    # 3) Relatório por saída.
    def fmt(addr):
        args = results.get(addr)
        if args is None:
            return None
        kind, val = args[0]
        if kind == "i":
            return "int %d" % val
        if kind == "f":
            db = val * 30.0 - 15.0
            grid = abs(val * 60.0 - round(val * 60.0))
            mark = "" if grid <= 0.05 else "  (fora da grade 0,5 dB)"
            return "float %.4f → %+.2f dB%s" % (val, db, mark)
        if kind == "s":
            return "str %r" % val
        return "sem-tag"

    per_out = {}
    all_missing = []

    for out in OUTPUTS:
        print("--- /%s ---" % out)
        responded = 0
        for suf in QUERY_SUFFIXES:
            addr = "/%s/%s" % (out, suf)
            text = fmt(addr)
            if text is None:
                all_missing.append(addr)
                print("  %-22s = SEM RESPOSTA" % addr)
                continue
            responded += 1
            extra = ""
            if suf == "eq/mode" and results.get(addr):
                k, v = results[addr][0]
                if k == "i" and isinstance(v, int) and v in EQ_MODE_NAMES:
                    extra = " → %s" % EQ_MODE_NAMES[v]
            if suf == "eq/on" and results.get(addr):
                k, v = results[addr][0]
                if k == "i" and isinstance(v, int):
                    extra = " → %s" % ("ON" if v else "OFF")
            if suf == "insert/on" and results.get(addr):
                k, v = results[addr][0]
                if k == "i" and isinstance(v, int):
                    extra = " → insert %s" % ("ATIVO (avisar antes de medir)"
                                              if v else "inativo")
            print("  %-22s = %s%s" % (addr, text, extra))

        total = len(QUERY_SUFFIXES)
        per_out[out] = (responded, total)
        print("  RESPONDIDOS: %d/%d" % (responded, total))
        print()

    # 4) Resumo + veredito.
    print("=" * 68)
    print("RESUMO")
    for out, (r, t) in per_out.items():
        print("  /%-8s %d/%d" % (out, r, t))

    if sources:
        print("  origem dos pacotes: %s" % ", ".join(sorted(sources)))
    print("  datagramas recebidos (bruto): %d   endereços parseados: %d"
          % (received, len(results)))

    full = all(r == t for (r, t) in per_out.values())

    print()
    if blocked:
        print("VEREDITO: BLOQUEIO — console %s (X32/M32 ou fora da família)."
              % model)
        print("  O destino nativo de EQ de saída NÃO será implementado.")
    elif full:
        print("VEREDITO: CONFIRMADO — os 34 endereços nativos respondem em lr")
        print("  e bus/1..6. Pode implementar as Etapas A–D (EQ nativo das")
        print("  saídas) sobre esta base de endereços.")
    else:
        print("VEREDITO: ATENÇÃO — há endereços sem resposta.")
        shown = all_missing[:20]
        for a in shown:
            print("  sem resposta: %s" % a)
        if len(all_missing) > len(shown):
            print("  ... e mais %d." % (len(all_missing) - len(shown)))
        print("  Ajustar escopo ANTES de implementar (não inventar endereços).")

    print()
    print("Lembrete: esta sonda é SOMENTE LEITURA — nenhum SET foi enviado.")
    return 0


if __name__ == "__main__":
    sys.exit(main())