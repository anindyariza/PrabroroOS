#!/usr/bin/env python3
# bootloader_test.py - uji bootloader di QEMU (butuh qemu-system-i386, as, ld).
#
# 1. Memuat "kernel" tiruan (pola byte unik per sektor, sampai 350 KB) lewat dua jalur:
#    disket (CHS, -fda) dan disk keras (LBA, IDE). Isi memori di 0x10000 dibandingkan
#    byte demi byte; muatan besar sengaja melintasi beberapa batas DMA 64 KB.
# 2. Boot image asli (build/prabroro.img) lewat kedua jalur sampai muncul prompt shell.
#
# Jalankan: make test-bootloader
import json, os, shutil, socket, subprocess, sys, tempfile, time

QEMU = os.environ.get("QEMU", "qemu-system-i386")
AS = os.environ.get("AS", "as")
LD = os.environ.get("LD", "ld")
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BOOT_S = os.path.join(ROOT, "boot", "boot.S")
REAL_IMG = os.path.join(ROOT, "build", "prabroro.img")
SIZES = [1, 17, 18, 19, 90, 300, 700]   # jumlah sektor kernel tiruan


class Qemu:
    def __init__(self, tmp, drive_args):
        self.sock_path = os.path.join(tmp, "qmp.sock")
        cmd = [QEMU] + drive_args + ["-m", "64", "-display", "none", "-serial", "null", "-no-reboot",
                                     "-qmp", f"unix:{self.sock_path},server,nowait"]
        self.proc = subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        for _ in range(100):
            if os.path.exists(self.sock_path):
                break
            time.sleep(0.1)
        self.sock = socket.socket(socket.AF_UNIX)
        self.sock.connect(self.sock_path)
        self.f = self.sock.makefile("rwb", buffering=0)
        self.f.readline()
        self.cmd("qmp_capabilities")

    def cmd(self, name, **args):
        self.f.write((json.dumps({"execute": name, "arguments": args}) + "\n").encode())
        while True:
            obj = json.loads(self.f.readline())
            if "return" in obj or "error" in obj:
                return obj

    def dump(self, addr, size, path):
        if os.path.exists(path):
            os.remove(path)
        self.cmd("pmemsave", val=addr, size=size, filename=path)
        for _ in range(50):
            if os.path.exists(path) and os.path.getsize(path) == size:
                break
            time.sleep(0.1)
        return open(path, "rb").read() if os.path.exists(path) else b""

    def close(self):
        try:
            self.cmd("quit")
        except Exception:
            pass
        try:
            self.proc.wait(timeout=5)
        except Exception:
            self.proc.kill()


def drive(mode, img):
    return ["-fda", img] if mode == "floppy" else ["-drive", f"format=raw,file={img}"]


def build_test_image(tmp, sectors):
    # Muatan: cli; hlt; jmp -3, lalu pola yang berbeda untuk tiap sektor
    size = sectors * 512
    payload = bytearray((i * 31 + (i >> 9) * 17 + 5) & 0xFF for i in range(size))
    payload[0:4] = bytes([0xFA, 0xF4, 0xEB, 0xFD])
    obj, binf, img = (os.path.join(tmp, n) for n in ("b.o", "b.bin", "t.img"))
    subprocess.check_call([AS, "--32", "--defsym", f"KSECTORS={sectors}", "-o", obj, BOOT_S])
    subprocess.check_call([LD, "-m", "elf_i386", "-Ttext", "0x7C00", "--oformat", "binary", "-o", binf, obj])
    boot = open(binf, "rb").read()
    assert len(boot) == 512, "boot sector harus tepat 512 byte"
    with open(img, "wb") as f:
        f.write(boot + bytes(payload) + b"\0" * (512 * 2880 - 512 - size))
    return img, bytes(payload)


def vga_text(data):
    return "\n".join("".join(chr(data[(r * 80 + c) * 2]) if 32 <= data[(r * 80 + c) * 2] < 127 else " "
                             for c in range(80)).rstrip() for r in range(25))


def main():
    if shutil.which(QEMU) is None:
        print(f"SKIP: {QEMU} tidak ditemukan (pasang qemu-system-x86 untuk menjalankan uji ini)")
        return 0
    tmp = tempfile.mkdtemp(prefix="bootloader_test_")
    fails = 0
    try:
        for mode in ("floppy", "disk"):
            for n in SIZES:
                img, payload = build_test_image(tmp, n)
                vm = Qemu(tmp, drive(mode, img))
                try:
                    time.sleep(2.0)
                    got = vm.dump(0x10000, len(payload), os.path.join(tmp, "mem.bin"))
                finally:
                    vm.close()
                ok = got == payload
                fails += not ok
                print(f"[{mode:6s}] kernel tiruan {n:3d} sektor ({n * 512 // 1024:3d} KB): "
                      f"{'LULUS' if ok else 'GAGAL (isi memori berbeda)'}")
        if os.path.exists(REAL_IMG):
            for mode in ("floppy", "disk"):
                vm = Qemu(tmp, drive(mode, REAL_IMG))
                try:
                    time.sleep(3.5)
                    text = vga_text(vm.dump(0xB8000, 4000, os.path.join(tmp, "vga.bin")))
                finally:
                    vm.close()
                ok = "root@prabroro:#" in text
                fails += not ok
                print(f"[{mode:6s}] image asli sampai prompt shell: {'LULUS' if ok else 'GAGAL'}")
        else:
            print("LEWATI: build/prabroro.img belum ada (jalankan make dulu)")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print("bootloader: " + ("ADA YANG GAGAL" if fails else "SEMUA LULUS"))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
