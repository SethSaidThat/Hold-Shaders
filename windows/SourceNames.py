"""Make compiler diagnostics refer to source-relative files in an unsigned Windows NG build."""
from pathlib import Path
import re
import pefile


def relative_source(path):
    name = path.replace(b"\\", b"/")
    for key in (b"/CommonLibSSE", b"/src/", b"/Experiments/Compat/", b"/include/", b"/Compat/"):
        if key in name:
            return name[name.index(key) + 1:]
    return name.rsplit(b"/", 1)[-1]


def normalize(raw):
    pe = pefile.PE(data=raw, fast_load=True)
    if pe.OPTIONAL_HEADER.DATA_DIRECTORY[4].Size or pe.OPTIONAL_HEADER.CheckSum:
        raise ValueError("Use an unsigned build before calculating checksums")
    pe.parse_data_directories(directories=[0])
    tag = next(e for e in pe.DIRECTORY_ENTRY_EXPORT.symbols if e.name == b"SKSEPlugin_Version")
    if pe.get_data(tag.address + 8, 15).split(b"\0", 1)[0] != b"WindowsNG":
        raise ValueError("Wrong plugin")
    out = bytearray(raw)
    # Precompiled dependencies can retain absolute __FILE__ paths. Only replace
    # whole, null-terminated source filenames in the read-only data section.
    section = next(s for s in pe.sections if s.Name.rstrip(b"\0") == b".rdata")
    data = section.get_data()
    paths = rb"(?<![ -~])[A-Za-z]:[\\/][ -~]{1,490}\.(?:cpp|h|hpp|inl)(?=\0)"
    for found in re.finditer(paths, data):
        name = found.group()
        relative = relative_source(name)
        start = section.PointerToRawData + found.start()
        out[start:start + len(name)] = relative.ljust(len(name), b"\0")
    assert len(out) == len(raw)
    for s in pe.sections:
        if s.Name != section.Name:
            pos = s.PointerToRawData
            assert out[pos:pos + s.SizeOfRawData] == raw[pos:pos + s.SizeOfRawData]
    if re.search(rb"[A-Za-z]:[\\/](?:Users|[ -~]{1,480}?[\\/](?:src|include)[\\/])", bytes(out)):
        raise ValueError("Check remaining absolute paths")
    return bytes(out)


if __name__ == "__main__":
    import argparse
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("input", type=Path)
    ap.add_argument("output", type=Path)
    args = ap.parse_args()
    with args.output.open("xb") as dest:
        dest.write(normalize(args.input.read_bytes()))
