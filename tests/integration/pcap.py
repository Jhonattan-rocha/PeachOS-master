"""
Leitor mínimo de pcap para os testes de rede.

O QEMU grava todo quadro que passa pela placa (-object filter-dump) num
arquivo pcap. Este módulo lê esse arquivo e decodifica o que o PeachOS usa
(Ethernet, ARP, IPv4, UDP, ICMP, DHCP), conferindo os checksums com uma
implementação própria, independente da do kernel.
"""

from __future__ import annotations

import struct
from dataclasses import dataclass, field
from pathlib import Path


@dataclass
class Packet:
    time: float
    src_mac: str
    dst_mac: str
    kind: str                       # "arp", "dhcp", "udp", "icmp", "ipv4", "outro"
    fields: dict = field(default_factory=dict)
    checksums_ok: bool = True


def mac(b: bytes) -> str:
    return ":".join(f"{x:02x}" for x in b)


def ip(b: bytes) -> str:
    return ".".join(str(x) for x in b)


def internet_checksum(data: bytes) -> int:
    """Soma de complemento de um (RFC 1071). Num bloco certo, dá 0xFFFF."""
    if len(data) % 2:
        data += b"\0"
    total = sum(struct.unpack(f"!{len(data) // 2}H", data))
    while total >> 16:
        total = (total & 0xFFFF) + (total >> 16)
    return total


def dhcp_options(raw: bytes) -> dict[int, bytes]:
    options, i = {}, 0
    while i < len(raw) and raw[i] != 255:
        if raw[i] == 0:
            i += 1
            continue
        code, size = raw[i], raw[i + 1]
        options[code] = raw[i + 2:i + 2 + size]
        i += 2 + size
    return options


def decode(time: float, frame: bytes) -> Packet:
    dst, src, ethertype = frame[0:6], frame[6:12], struct.unpack("!H", frame[12:14])[0]
    p = Packet(time, mac(src), mac(dst), "outro")
    body = frame[14:]
    if ethertype == 0x0806:
        oper = struct.unpack("!H", body[6:8])[0]
        p.kind = "arp"
        p.fields = {"oper": oper, "sha": mac(body[8:14]), "spa": ip(body[14:18]),
                    "tha": mac(body[18:24]), "tpa": ip(body[24:28])}
        return p
    if ethertype != 0x0800:
        return p

    header_len = (body[0] & 0x0F) * 4
    total = struct.unpack("!H", body[2:4])[0]
    p.kind = "ipv4"
    p.checksums_ok = internet_checksum(body[:header_len]) == 0xFFFF
    p.fields = {"src": ip(body[12:16]), "dst": ip(body[16:20]), "proto": body[9]}
    payload = body[header_len:total]
    if body[9] == 1:
        p.kind = "icmp"
        p.fields["type"] = payload[0]
        p.checksums_ok &= internet_checksum(payload) == 0xFFFF
    elif body[9] == 17:
        sport, dport, length, checksum = struct.unpack("!HHHH", payload[:8])
        pseudo = body[12:20] + struct.pack("!BBH", 0, 17, length)
        if checksum:
            p.checksums_ok &= internet_checksum(pseudo + payload[:length]) == 0xFFFF
        p.kind = "udp"
        p.fields.update(sport=sport, dport=dport, data=payload[8:length])
        if {sport, dport} == {67, 68}:
            m = payload[8:length]
            options = dhcp_options(m[240:])
            p.kind = "dhcp"
            p.fields.update(op=m[0], xid=m[4:8].hex(), yiaddr=ip(m[16:20]), chaddr=mac(m[28:34]),
                            magic=m[236:240].hex(), type=options.get(53, b"\0")[0],
                            options=options)
    return p


def read(path: Path) -> list[Packet]:
    data = Path(path).read_bytes()
    magic = struct.unpack("<I", data[:4])[0]
    if magic != 0xA1B2C3D4:
        raise ValueError(f"{path}: não é um pcap (little-endian, microssegundos)")
    packets, offset = [], 24
    while offset + 16 <= len(data):
        sec, usec, captured, _ = struct.unpack("<IIII", data[offset:offset + 16])
        frame = data[offset + 16:offset + 16 + captured]
        packets.append(decode(sec + usec / 1e6, frame))
        offset += 16 + captured
    return packets
