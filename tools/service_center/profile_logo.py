"""Validate the boot PNG and convert it to an indexed LVGL image."""
from io import BytesIO

from .horizon_profiles import ProfileError

LOGO_WIDTH = 113
LOGO_HEIGHT = 132
LOGO_BYTES = 256 * 4 + LOGO_WIDTH * LOGO_HEIGHT
MAX_LOGO_PNG = 128 * 1024


def encode_logo(png: bytes) -> bytes:
    from PIL import Image

    if not isinstance(png, bytes) or len(png) > MAX_LOGO_PNG:
        raise ProfileError("Логотип PNG должен занимать до 128 КиБ.")
    try:
        with Image.open(BytesIO(png), formats=("PNG",)) as source:
            if source.size != (LOGO_WIDTH, LOGO_HEIGHT) or getattr(source, "n_frames", 1) != 1:
                raise ProfileError(f"Допустим прозрачный PNG {LOGO_WIDTH} × {LOGO_HEIGHT} пикселей.")
            source.verify()
        with Image.open(BytesIO(png), formats=("PNG",)) as source:
            image = source.convert("RGBA")
    except (OSError, ValueError, Image.DecompressionBombError) as error:
        raise ProfileError("Не удалось прочитать логотип PNG.") from error
    alpha = image.getchannel("A")
    bounds = alpha.getbbox()
    if not bounds or bounds[0] == 0 or bounds[1] == 0 or bounds[2] == LOGO_WIDTH or bounds[3] == LOGO_HEIGHT:
        raise ProfileError("Оставь вокруг изображения прозрачный фон.")

    # Transparent pixels share a single color so quantization does not waste
    # palette entries on their invisible RGB values.
    clean = Image.new("RGBA", image.size)
    clean.paste(image, mask=alpha.point(lambda value: 255 if value else 0))
    indexed = clean.quantize(colors=255, method=Image.Quantize.FASTOCTREE)
    colors = indexed.getpalette("RGBA")
    palette = bytearray(256 * 4)
    for i in range(0, len(colors), 4):
        red, green, blue, opacity = colors[i:i + 4]
        palette[i:i + 4] = bytes((blue, green, red, opacity))
    pixels = bytes(index if opacity else 255 for index, opacity in zip(indexed.tobytes(), alpha.tobytes()))
    return bytes(palette) + pixels
