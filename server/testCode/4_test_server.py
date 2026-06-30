import fitz
import pytest
from PIL import Image
from mainCode.server import load_pdf, render_page, image_to_bitmap, app
import mainCode.server as server


def create_test_pdf(path: str, num_pages: int = 3):
    doc = fitz.open()
    for i in range(num_pages):
        page = doc.new_page(width=595, height=842)
        page.insert_text((100, 200), f"Page {i + 1}", fontsize=48)
    doc.save(path)
    doc.close()


@pytest.fixture
def test_pdf(tmp_path):
    pdf_path = str(tmp_path / "test.pdf")
    create_test_pdf(pdf_path, num_pages=3)
    return pdf_path


def test_load_pdf_returns_doc_and_page_count(test_pdf):
    doc, total = load_pdf(test_pdf)
    assert total == 3
    assert doc is not None
    doc.close()


def test_render_page_returns_800x480_image(test_pdf):
    doc, _ = load_pdf(test_pdf)
    img = render_page(doc, 0)
    assert img.size == (800, 480)
    assert img.mode == "L"
    doc.close()


def test_render_page_all_pages(test_pdf):
    doc, total = load_pdf(test_pdf)
    for i in range(total):
        img = render_page(doc, i)
        assert img.size == (800, 480)
    doc.close()


def test_image_to_bitmap_size():
    img = Image.new("L", (800, 480), color=128)
    result = image_to_bitmap(img)
    assert len(result) == 48000


def test_image_to_bitmap_all_black():
    img = Image.new("L", (800, 480), color=0)
    result = image_to_bitmap(img)
    assert all(b == 0xFF for b in result)


def test_image_to_bitmap_all_white():
    img = Image.new("L", (800, 480), color=255)
    result = image_to_bitmap(img)
    assert all(b == 0x00 for b in result)


@pytest.fixture
def client(test_pdf):
    server._doc, server._total_pages = load_pdf(test_pdf)
    app.config["TESTING"] = True
    with app.test_client() as c:
        yield c


def test_info_returns_total_pages(client):
    res = client.get("/info")
    assert res.status_code == 200
    data = res.get_json()
    assert data["total_pages"] == 3


def test_page_returns_48000_bytes(client):
    res = client.get("/page/0")
    assert res.status_code == 200
    assert len(res.data) == 48000


def test_page_out_of_range_returns_404(client):
    res = client.get("/page/99")
    assert res.status_code == 404
