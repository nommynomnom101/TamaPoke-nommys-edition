"""Test-only Web Serial and Espressif ROM/stub protocol peer. Never bundled."""
import base64
import functools
import hashlib
import operator
import struct
import zlib

PORT = """
window.requests = 0;
window.opens = 0;
window.closes = 0;
window.fault = '';
class TestPort extends EventTarget {
  getInfo() { return {usbVendorId:0x303a, usbProductId:0x1001} }
  async setSignals() {}
  async open() {
    if (window.fault === 'busy') throw Error('Port in use');
    window.opens++;
    this.readable = new ReadableStream({start: c => {this.rx = c}});
    this.writable = new WritableStream({write: async bytes => {
      if (bytes[2] === 0x11 && window.fault === 'unplug') {
        this.dispatchEvent(new Event('disconnect'));
        throw Error('Cable removed');
      }
      const result = await window.exchange(btoa(String.fromCharCode(...bytes)));
      this.rx.enqueue(Uint8Array.from(atob(result), c => c.charCodeAt(0)));
    }});
  }
  async close() {
    if (this.readable.locked || this.writable.locked) throw Error("Port locked");
    this.readable = this.writable = null;
    window.closes++;
  }
}
Object.defineProperty(navigator, "serial", {value: {requestPort: async () => {
  if (!navigator.userActivation.isActive) throw Error('No user activation');
  window.requests++;
  if (window.fault === 'cancel') throw new DOMException('Cancelled', 'NotFoundError');
  return new TestPort();
}}});
"""


def frame(packet):
    return b"\xc0" + packet.replace(b"\xdb", b"\xdb\xdd").replace(b"\xc0", b"\xdb\xdc") + b"\xc0"


class Device:
    def __init__(self):
        self.flash = bytearray(b"\x5a") * (1 << 24)  # occupied, including NVS
        self.fault = ""
        self.events = []
        self.errors = []
        self.stub = False

    def exchange(self, encoded):
        try:
            raw = base64.b64decode(encoded)
            assert raw[0] == raw[-1] == 0xc0
            pkt = raw[1:-1].replace(b"\xdb\xdc", b"\xc0").replace(b"\xdb\xdd", b"\xdb")
            if len(pkt) == 4:
                ack, = struct.unpack("<I", pkt)
                assert ack == self.sent
                if ack == len(self.stream):
                    return base64.b64encode(frame(hashlib.md5(self.stream).digest())).decode()
                self.sent = min(len(self.stream),ack+4096)
                return base64.b64encode(frame(self.stream[ack:self.sent])).decode()
            direction, op, length, checksum = struct.unpack("<BBHI", pkt[:8])
            assert direction == 0 and length == len(pkt)-8
            reply = self.handle(op, pkt[8:], checksum)
            return base64.b64encode(reply).decode()
        except Exception as e:
            self.errors.append(str(e))
            raise

    def handle(self, op, data, checksum):
        def reply(body=b"", value=0, status=0):
            body += bytes([status, 0]) + (b"" if self.stub else bytes(2))
            return frame(struct.pack("<BBHI", 1, op, len(body), value) + body)

        if op == 8:  # ROM SYNC
            self.stub = False
            return reply(value=0x55201207) * 8
        if op == 0x14:  # GET_SECURITY_INFO
            return reply(struct.pack("<5I", int(self.fault == "secure"), 0, 0,
                                     5 if self.fault == "chip" else 9, 1))
        if op == 0xa:  # READ_REG, SPI JEDEC ID and USB Serial/JTAG
            addr, = struct.unpack("<I", data)
            regs = {0x60002058: 0x1740ef if self.fault == "size" else 0x1840ef,
                    0x3fcef14c: 3}
            return reply(value=regs.get(addr, 0))
        if op == 9:  # SPI peripheral setup, no flash write
            return reply()
        if op in (7, 0x11):
            size, seq, _, _ = struct.unpack("<4I", data[:16])
            assert len(data[16:]) == size
            assert functools.reduce(operator.xor, data[16:], 0xef) == checksum
        if op in (5, 7):  # RAM stub upload
            return reply()
        if op == 6:
            response = reply()
            self.stub = True
            return response + frame(b"OHAI")
        assert self.stub, "Expected RAM stub"
        if op == 0xd2:
            addr, size, block, _ = struct.unpack("<4I", data)
            assert block == 4096 and 0 < size <= 131072 and addr+size <= 0x310000
            if self.fault == "read":
                return reply(status=1)
            self.stream = self.flash[addr:addr+size]
            if self.fault=="tail" and self.events and addr+size==self.end:
                self.stream[-1] ^= 1
            self.sent = min(size, block)
            return reply()+frame(self.stream[:self.sent])
        if op == 0xd0:
            self.events.append("erase")
            if self.fault == "erase":
                return reply(status=1)
            self.flash[:] = b"\xff" * len(self.flash)
        elif op == 0x10:
            self.size, self.blocks, _, self.off = struct.unpack("<4I", data)
            self.events.append(("write", self.off, self.size))
            self.end=self.off+((self.size+4095)//4096)*4096
            self.flash[self.off:self.end]=b"\xff"*(self.end-self.off)
            self.payload = bytearray()
            self.seq = 0
        elif op == 0x11:
            assert seq == self.seq
            self.seq += 1
            self.payload.extend(data[16:])
        elif op == 0x12:
            assert data == struct.pack("<I", 1) and self.seq == self.blocks
            payload = zlib.decompress(self.payload)
            assert len(payload) == self.size
            padded = payload.ljust((self.size+4095)//4096*4096, b"\xff")
            self.flash[self.off:self.off+len(padded)] = padded
        elif op == 0x13:
            start, length, _, _ = struct.unpack("<4I", data)
            self.events.append(("verify", start, length))
            if self.fault == "verify":
                return reply(bytes(16))
            return reply(hashlib.md5(self.flash[start:start+length]).digest())
        else:
            raise AssertionError(f"Unexpected opcode {op:#x}")
        return reply()
