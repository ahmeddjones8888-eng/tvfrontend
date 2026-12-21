#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""mksvc.py <tvh host> [htsp port] [orbital] - test data for the service list (uitest "svc:<file>"):
the replies of our tvheadend fork to getServices/getBouquets over HTSP, in the form svcsrc.c hands them to
svclist.c: {"sources": {...}, "services": {...}, "bouquets": {...}}. Anonymous login (a tvh that
allows it, e.g. one started with --noacl)."""
import json, socket, struct, sys

T_MAP, T_S64, T_STR, T_BIN, T_LIST = 1, 2, 3, 4, 5


def field(k, v):
    if isinstance(v, int):
        t, d = T_S64, v.to_bytes(8, 'little', signed=True).rstrip(b'\0') if v else b''
    else:
        t, d = T_STR, str(v).encode()
    kb = k.encode()
    return bytes([t, len(kb)]) + struct.pack('>I', len(d)) + kb + d


def dec(b, as_list=False):
    r = [] if as_list else {}
    i = 0
    while i < len(b):
        t, nl = b[i], b[i + 1]
        dl = struct.unpack('>I', b[i + 2:i + 6])[0]
        i += 6
        k = b[i:i + nl].decode(errors='replace')
        i += nl
        d = b[i:i + dl]
        i += dl
        v = (dec(d) if t == T_MAP else dec(d, True) if t == T_LIST else d.decode(errors='replace') if t == T_STR
             else int.from_bytes(d, 'little', signed=len(d) == 8) if t == T_S64 else d.hex())
        if as_list:
            r.append(v)
        else:
            r[k] = v
    return r


class Htsp:
    def __init__(self, host, port):
        self.s = socket.create_connection((host, port), timeout=30)
        self.seq = 0

    def call(self, method, **args):
        self.seq += 1
        m = dict(method=method, seq=self.seq, **args)
        b = b''.join(field(k, v) for k, v in m.items())
        self.s.sendall(struct.pack('>I', len(b)) + b)
        while True:
            h = b''
            while len(h) < 4:
                h += self.s.recv(4 - len(h))
            n = struct.unpack('>I', h)[0]
            b = b''
            while len(b) < n:
                b += self.s.recv(n - len(b))
            r = dec(b)
            if r.get('seq') == self.seq:
                return r


host = sys.argv[1]
port = int(sys.argv[2]) if len(sys.argv) > 2 else 9982
orbital = sys.argv[3] if len(sys.argv) > 3 else '19.2E'
h = Htsp(host, port)
h.call('hello', htspversion=43, clientname='mksvc', clientversion='1')
# sources as svcsrc.c makes them: one per orbital position, one per network without one
src = {}
for n in h.call('getServices', summary=1).get('networks', []):
    label = n.get('orbital') or n.get('network', '')
    if not label:
        continue
    e = src.setdefault(label, {'label': label, **({'orbital': label} if n.get('orbital') else {'network': label}),
                               'services': 0})
    e['services'] += n.get('services', 0)
svcs, off = [], 0
while True:
    r = h.call('getServices', orbital=orbital, offset=off, limit=5000)
    svcs += r.get('services', [])
    off += len(r.get('services', []))
    if not r.get('services') or off >= r.get('total', 0):
        break
bqs = []
for b in h.call('getBouquets').get('bouquets', []):
    if b.get('orbital', '').lower() != orbital.lower():
        continue
    b['services'] = h.call('getBouquets', bouquetId=b['bouquetId']).get('services', [])
    bqs.append(b)


def pos(label):
    try:
        return float(label[:-1]) * (1 if label[-1] == 'E' else -1) if label[-1] in 'EW' else None
    except ValueError:
        return None


# as svcsrc.c: the orbital positions from west to east, then the rest by name
srcs = sorted(src.values(), key=lambda e: (pos(e['label']) is None, pos(e['label']) or 0, e['label'].lower()))
json.dump({'sources': {'sources': srcs}, 'services': {'orbital': orbital, 'services': svcs},
           'bouquets': {'orbital': orbital, 'bouquets': bqs}}, sys.stdout, ensure_ascii=False)
