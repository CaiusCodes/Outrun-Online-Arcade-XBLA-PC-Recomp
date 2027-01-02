"""Original Xbox 32-bit textures: Morton order ("swizzled") to plain rows.

The texel address is made by interleaving the bits of x and y, x first. When one side is longer, its remaining
high bits follow on top. Every mip level is stored on its own, one after the other.
"""
from sumo_model import texture_info


def swizzle_masks(width, height):
    """returns (x mask, y mask): the address bits that belong to x and to y"""
    x_mask = 0
    y_mask = 0
    address_bit = 1
    size_bit = 1
    while size_bit < width or size_bit < height:
        if size_bit < width:
            x_mask |= address_bit
            address_bit <<= 1
        if size_bit < height:
            y_mask |= address_bit
            address_bit <<= 1
        size_bit <<= 1
    return x_mask, y_mask


def unswizzle_level(data, at, width, height):
    x_mask, y_mask = swizzle_masks(width, height)
    out = bytearray(width * height * 4)
    target = 0
    y_address = 0
    for y in range(height):
        x_address = 0
        for x in range(width):
            source = at + (x_address | y_address) * 4
            out[target:target + 4] = data[source:source + 4]
            target += 4
            x_address = (x_address - x_mask) & x_mask      # next x: counts up in the x bits only
        y_address = (y_address - y_mask) & y_mask
    return bytes(out)


def unswizzle_chain(data, format_word):
    """one face with all its mip levels"""
    fmt, mips, width, height, cube = texture_info(format_word)
    out = b""
    at = 0
    for level in range(mips):
        w = max(1, width >> level)
        h = max(1, height >> level)
        out += unswizzle_level(data, at, w, h)
        at += w * h * 4
    return out
