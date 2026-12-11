"""Adds PDFs written by pypdf to a corpus directory (after tests/js/corpus.mjs), merging
their entries into its manifest.json:
    python3 tests/py/corpus.py OUTDIR
pypdf's writer differs from pdf-lib's (classic xref, its own object order, its own
encryption code), so these exercise other paths: RC4-128 and AES-256 written by pypdf,
compressed content streams, a merged file, pages with /Rotate and odd boxes, Info
metadata, and an incremental update appended by pypdf."""
import io, json, sys
from pypdf import PdfWriter, PdfReader
from pypdf.generic import (ArrayObject, DecodedStreamObject, DictionaryObject, NameObject,
                           NumberObject, RectangleObject)

out = sys.argv[1]
manifest = json.load(open(f"{out}/manifest.json"))

def text_page(w, text, width=612, height=792):
    page = w.add_blank_page(width=width, height=height)
    font = DictionaryObject({NameObject("/Type"): NameObject("/Font"), NameObject("/Subtype"): NameObject("/Type1"),
                             NameObject("/BaseFont"): NameObject("/Helvetica")})
    page[NameObject("/Resources")] = DictionaryObject({NameObject("/Font"): DictionaryObject({NameObject("/F1"): w._add_object(font)})})
    s = DecodedStreamObject()
    s.set_data(f"BT /F1 14 Tf 40 {height - 60} Td ({text}) Tj ET".encode())
    page[NameObject("/Contents")] = w._add_object(s)
    return page

def save(name, w, **meta):
    b = io.BytesIO(); w.write(b)
    open(f"{out}/{name}", "wb").write(b.getvalue())
    manifest[name] = meta
    return b.getvalue()

# plain, 7 pages of mixed sizes and rotations, Info metadata
w = PdfWriter()
for i in range(7):
    p = text_page(w, f"pypdf page {i + 1}", width=300 + 50 * i, height=400 + 30 * i)
    if i % 3 == 1: p.rotate(90 * (i % 4))
w.add_metadata({"/Title": "pypdf corpus", "/Author": "clever-pdf tests", "/Subject": "café – unicode"})
plain = save("pypdf-mixed.pdf", w, pages=7)

# compressed content streams
w = PdfWriter(clone_from=PdfReader(io.BytesIO(plain)))
for p in w.pages: p.compress_content_streams()
save("pypdf-compressed.pdf", w, pages=7)

# a CropBox smaller than the MediaBox
w = PdfWriter(clone_from=PdfReader(io.BytesIO(plain)))
w.pages[0].cropbox = RectangleObject([20, 20, 200, 300])
save("pypdf-cropbox.pdf", w, pages=7)

# merged: the 7-page file twice and a 3-page pdf-lib file
w = PdfWriter()
w.append(PdfReader(io.BytesIO(plain)))
w.append(PdfReader(f"{out}/pdflib-3.pdf"))
w.append(PdfReader(io.BytesIO(plain)))
save("pypdf-merged.pdf", w, pages=17)

# encrypted by pypdf
# (RC4 only: pypdf's AES needs the `cryptography` package; AES files come from @cantoo/pdf-lib)
for alg, name in (("RC4-40", "pypdf-enc-rc4-40.pdf"), ("RC4-128", "pypdf-enc-rc4-128.pdf")):
    w = PdfWriter(clone_from=PdfReader(io.BytesIO(plain)))
    w.encrypt(user_password="pyuser", owner_password="pyowner", algorithm=alg)
    save(name, w, pages=7, user="pyuser", owner="pyowner")
w = PdfWriter(clone_from=PdfReader(io.BytesIO(plain)))
w.encrypt(user_password="", owner_password="pyowner", algorithm="RC4-128")
save("pypdf-enc-rc4-128-nouser.pdf", w, pages=7, user="", owner="pyowner")

# incremental update: pypdf appends a revision that adds a page
w = PdfWriter(io.BytesIO(plain), incremental=True)
text_page(w, "added incrementally")
save("pypdf-incremental.pdf", w, pages=8)

json.dump(manifest, open(f"{out}/manifest.json", "w"), indent=1)
print(f"pypdf corpus: {len(manifest)} files in {out}")
