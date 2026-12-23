"""Write a valid two-page PDF with an unused 78 MiB stream between pages."""
with open("large.pdf", "wb") as file:
    offsets = []

    def obj(value):
        offsets.append(file.tell())
        file.write(f"{len(offsets)} 0 obj\n".encode() + value + b"\nendobj\n")

    def page(number, rgb):
        obj(f"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 90 60] /Resources << >> /Contents {number} 0 R >>".encode())
        operators = f"{rgb} rg 0 0 90 60 re f\n".encode()
        obj(f"<< /Length {len(operators)} >>\nstream\n".encode() + operators + b"endstream")

    file.write(b"%PDF-1.6\n%\xff\xff\xff\xff\n")
    obj(b"<< /Type /Catalog /Pages 2 0 R >>")
    obj(b"<< /Type /Pages /Count 2 /Kids [3 0 R 6 0 R] >>")
    page(4, "1 0 0")
    offsets.append(file.tell())
    size = 78 * 1024 * 1024
    file.write(f"5 0 obj\n<< /Length {size} >>\nstream\n".encode())
    file.seek(size, 1)
    file.write(b"\nendstream\nendobj\n")
    page(7, "0 0 1")
    xref = file.tell()
    file.write(b"xref\n0 8\n0000000000 65535 f \n")
    for pos in offsets:
        file.write(f"{pos:010} 00000 n \n".encode())
    file.write(f"trailer\n<< /Size 8 /Root 1 0 R >>\nstartxref\n{xref}\n%%EOF\n".encode())
