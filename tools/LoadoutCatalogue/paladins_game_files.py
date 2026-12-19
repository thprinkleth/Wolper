"""Reads item icons and UI textures from an installed Paladins client.

assembly.dat names every item's icon asset. Talent and card art are Texture2D
exports of the cooked UE3 packages (version 893, LZO-compressed). Shop item art
is a frame of the ItemCards sprite in the itemimagestack Scaleform movie, whose
images are Texture2D exports named after their movie and character id.
"""

import struct
import zlib

PACKAGE_TAG = 0x9E2A83C1

# assembly.dat column and list ids.
ITEM_ID = 616
ITEM_TYPE = 622
ITEM_ASSET = 592
ASSET_NAME = 758
ASSET_FRAME = 593
ASSET_LIST = 291

# Scaleform tags.
TAG_END = 0
TAG_SHOW_FRAME = 1
TAG_DEFINE_SHAPE = 2
TAG_PLACE_OBJECT2 = 26
TAG_DEFINE_SPRITE = 39
TAG_EXPORT_ASSETS = 56
TAG_DEFINE_EXTERNAL_IMAGE2 = 1009


def item_icons(assembly_path):
    """Returns {item id: (icon asset name, ItemCards frame or 0)} from CookedPCConsole/assembly.dat."""
    assets = {}
    item_assets = {}
    for list_id, row in Database(assembly_path).rows():
        if list_id == ASSET_LIST and ITEM_ASSET in row and isinstance(row.get(ASSET_NAME), str):
            assets[row[ITEM_ASSET]] = (row[ASSET_NAME], row.get(ASSET_FRAME, 0))
        if ITEM_TYPE in row and ITEM_ID in row and ITEM_ASSET in row:
            item_assets.setdefault(row[ITEM_ID], row[ITEM_ASSET])
    return {item: assets[asset] for item, asset in item_assets.items() if asset in assets}


def item_card_textures(package):
    """Returns {frame: texture name} for the ItemCards sprite of the package's itemimagestack movie."""
    movie = package.raw_data("swfmovie", "itemimagestack")
    if movie[:3] != b"GFX":
        raise ValueError("itemimagestack: not an uncompressed Scaleform movie")
    body = movie[8:]
    rect_bits = body[0] >> 3
    tags = scaleform_tags(body, (5 + 4 * rect_bits + 7) // 8 + 4)

    images = {}
    shape_images = {}
    sprites = {}
    exports = {}
    for code, payload in tags:
        if code == TAG_DEFINE_EXTERNAL_IMAGE2:
            # id, format, width, height, export name, file name
            character = struct.unpack_from("<I", payload)[0]
            position = 10 + 1 + payload[10]
            file_name = payload[position + 1:position + 1 + payload[position]].decode("ascii")
            images[character] = file_name.rsplit(".", 1)[0].lower()
        elif code == TAG_DEFINE_SHAPE:
            shape = struct.unpack_from("<H", payload)[0]
            position = 2 + (5 + 4 * (payload[2] >> 3) + 7) // 8
            # The first fill style of the shape's art is a bitmap fill (types 0x40-0x43).
            if payload[position] >= 1 and 0x40 <= payload[position + 1] <= 0x43:
                shape_images[shape] = struct.unpack_from("<H", payload, position + 2)[0]
        elif code == TAG_DEFINE_SPRITE:
            sprites[struct.unpack_from("<H", payload)[0]] = payload
        elif code == TAG_EXPORT_ASSETS:
            position = 2
            for _ in range(struct.unpack_from("<H", payload)[0]):
                character = struct.unpack_from("<H", payload, position)[0]
                end = payload.index(b"\0", position + 2)
                exports[payload[position + 2:end].decode("ascii")] = character
                position = end + 1

    textures = {}
    frame = 1
    shown = None
    for code, payload in scaleform_tags(sprites[exports["ItemCards"]], 4):
        if code == TAG_PLACE_OBJECT2 and payload[0] & 0x2:
            shown = struct.unpack_from("<H", payload, 3)[0]
        elif code == TAG_SHOW_FRAME:
            if shown in shape_images and shape_images[shown] in images:
                textures[frame] = images[shape_images[shown]]
            frame += 1
    return textures


def scaleform_tags(data, position):
    tags = []
    while position < len(data):
        header = struct.unpack_from("<H", data, position)[0]
        position += 2
        code, length = header >> 6, header & 0x3F
        if length == 0x3F:
            length = struct.unpack_from("<I", data, position)[0]
            position += 4
        tags.append((code, data[position:position + length]))
        position += length
        if code == TAG_END:
            break
    return tags


class Database:
    """The XOR 0x2A row database format of assembly.dat.

    A row starts with a two-byte token and holds column groups "<count> <type>"
    until a zero type byte. Types 0x1x-0x4x hold u8-u64 columns as <count field
    ids> <count values>, 0xAx one UTF-16 string as <field> <length> <chars>,
    and 0x6x <count> child lists as <field> <rows> (0xFFFF: a u32 count
    follows) followed by the nested rows.
    """

    WIDTHS = {0x1: "B", 0x2: "H", 0x3: "I", 0x4: "Q"}

    def __init__(self, path):
        self.data = bytes(byte ^ 0x2A for byte in path.read_bytes())

    def rows(self):
        """Yields (list id, {column: value}) for every row below the root."""
        # A header byte and a u32 precede the root row.
        self.position = 5
        rows = []
        self.read_row(None, rows)
        return rows[1:]

    def read_u16(self):
        value = struct.unpack_from("<H", self.data, self.position)[0]
        self.position += 2
        return value

    def read_row(self, list_id, rows):
        self.position += 2
        columns = {}
        rows.append((list_id, columns))
        while self.position + 1 < len(self.data):
            count, kind = self.data[self.position], self.data[self.position + 1]
            if kind == 0:
                return
            self.position += 2
            group = kind >> 4
            if group in self.WIDTHS:
                fields = struct.unpack_from(f"<{count}H", self.data, self.position)
                self.position += 2 * count
                values = struct.unpack_from(f"<{count}{self.WIDTHS[group]}", self.data, self.position)
                self.position += struct.calcsize(f"<{count}{self.WIDTHS[group]}")
                columns.update(zip(fields, values))
            elif group == 0xA:
                field = self.read_u16()
                length = self.read_u16()
                columns[field] = self.data[self.position:self.position + 2 * length].decode("utf-16le", "replace")
                self.position += 2 * length
            elif group == 0x6:
                for _ in range(count):
                    child_list = self.read_u16()
                    child_count = self.read_u16()
                    if child_count == 0xFFFF:
                        child_count = struct.unpack_from("<I", self.data, self.position)[0]
                        self.position += 4
                    for _ in range(child_count):
                        self.read_row(child_list, rows)
            else:
                raise ValueError(f"unknown column group {kind:#04x} at {self.position - 2:#x}")


def lzo1x_decompress(source, size):
    output = bytearray()
    position = 0

    def run_length(length, base):
        nonlocal position
        if length == 0:
            while source[position] == 0:
                length += 255
                position += 1
            length += base + source[position]
            position += 1
        return length

    def copy_match(start, count):
        if start < 0:
            raise ValueError("lzo: match before the start of the output")
        if len(output) - start >= count:
            output.extend(output[start:start + count])
        else:
            for offset in range(count):
                output.append(output[start + offset])

    state = "next instruction"
    length = 0
    if source[0] > 17:
        length = source[0] - 17
        position = 1
        if length < 4:
            state = "trailing literals"
        else:
            output.extend(source[position:position + length])
            position += length
            state = "after literal run"

    while True:
        if state == "next instruction":
            length = source[position]
            position += 1
            if length >= 16:
                state = "match"
                continue
            length = run_length(length, 15)
            output.extend(source[position:position + length + 3])
            position += length + 3
            state = "after literal run"
        elif state == "after literal run":
            length = source[position]
            position += 1
            if length >= 16:
                state = "match"
                continue
            copy_match(len(output) - 0x801 - (length >> 2) - (source[position] << 2), 3)
            position += 1
            state = "after match"
        elif state == "match":
            if length >= 64:
                start = len(output) - 1 - ((length >> 2) & 7) - (source[position] << 3)
                position += 1
                copy_match(start, (length >> 5) + 1)
            elif length >= 32:
                length = run_length(length & 31, 31)
                start = len(output) - 1 - ((source[position] >> 2) + (source[position + 1] << 6))
                position += 2
                copy_match(start, length + 2)
            elif length >= 16:
                start = len(output) - ((length & 8) << 11)
                length = run_length(length & 7, 7)
                start -= (source[position] >> 2) + (source[position + 1] << 6)
                position += 2
                if start == len(output):
                    break
                copy_match(start - 0x4000, length + 2)
            else:
                copy_match(len(output) - 1 - (length >> 2) - (source[position] << 2), 2)
                position += 1
            state = "after match"
        elif state == "after match":
            length = source[position - 2] & 3
            state = "next instruction" if length == 0 else "trailing literals"
        elif state == "trailing literals":
            output.extend(source[position:position + length])
            position += length
            length = source[position]
            position += 1
            state = "match"

    if len(output) != size:
        raise ValueError(f"lzo: expected {size} bytes, got {len(output)}")
    return bytes(output)


def decompress_chunk(data, offset, compression):
    tag, block_size, _, uncompressed_size = struct.unpack_from("<IIII", data, offset)
    if tag != PACKAGE_TAG:
        raise ValueError("bad compressed chunk")
    block_count = (uncompressed_size + block_size - 1) // block_size
    blocks = [struct.unpack_from("<II", data, offset + 16 + index * 8) for index in range(block_count)]
    position = offset + 16 + block_count * 8
    output = bytearray()
    for compressed, uncompressed in blocks:
        block = data[position:position + compressed]
        if compression & 0x2:
            output += lzo1x_decompress(block, uncompressed)
        elif compression & 0x1:
            output += zlib.decompress(block)
        else:
            raise ValueError(f"unsupported compression {compression:#x}")
        position += compressed
    return bytes(output)


class Reader:
    def __init__(self, data, position=0):
        self.data = data
        self.position = position

    def unpack(self, form):
        values = struct.unpack_from(form, self.data, self.position)
        self.position += struct.calcsize(form)
        return values if len(values) > 1 else values[0]

    def take(self, count):
        self.position += count
        return self.data[self.position - count:self.position]

    def string(self):
        length = self.unpack("<i")
        if length < 0:
            return self.take(-2 * length).decode("utf-16-le").rstrip("\0")
        return self.take(length).decode("latin-1").rstrip("\0")


class Package:
    """The names and exports of one cooked package."""

    def __init__(self, path):
        raw = path.read_bytes()
        header = Reader(raw)
        if header.unpack("<I") != PACKAGE_TAG:
            raise ValueError(f"{path.name}: not a package")
        header.unpack("<Ii")  # version, header size
        header.string()  # folder
        header.unpack("<I")  # flags
        name_count, name_offset, export_count, export_offset, import_count, import_offset = header.unpack("<iiiiii")
        header.take(4 * 5 + 16)  # depends, guid offsets, thumbnails, guid
        header.take(12 * header.unpack("<i"))  # generations
        header.take(8)  # engine and cooker versions
        compression = header.unpack("<I")
        chunks = [header.unpack("<iiii") for _ in range(header.unpack("<i"))]
        if chunks:
            data = bytearray(max(offset + size for offset, size, _, _ in chunks))
            data[:chunks[0][0]] = raw[:chunks[0][0]]
            for offset, _, compressed_offset, _ in chunks:
                block = decompress_chunk(raw, compressed_offset, compression)
                data[offset:offset + len(block)] = block
            raw = bytes(data)
        self.data = raw

        reader = Reader(raw, name_offset)
        self.names = []
        for _ in range(name_count):
            self.names.append(reader.string().lower())
            reader.take(8)  # flags

        reader.position = import_offset
        self.import_names = []
        for _ in range(import_count):
            reader.take(16 + 4)  # class package, class name, outer
            self.import_names.append(self.read_name(reader))

        reader.position = export_offset
        self.exports = []
        for _ in range(export_count):
            class_index, _, _ = reader.unpack("<iii")  # class, super, outer
            name = self.read_name(reader)
            reader.take(12)  # archetype, object flags
            size, offset = reader.unpack("<ii")
            reader.take(4)  # export flags
            reader.take(4 * reader.unpack("<i") + 16 + 4)  # net objects, guid, package flags
            class_name = self.import_names[-class_index - 1] if class_index < 0 else ""
            self.exports.append((class_name, name, offset, size))
        self.texture_names = {name for class_name, name, _, _ in self.exports if class_name == "texture2d"}

    def read_name(self, reader):
        index, number = reader.unpack("<ii")
        name = self.names[index]
        return name if number == 0 else f"{name}_{number - 1}"

    def raw_data(self, class_name, name):
        """Returns the RawData byte array property of the named export."""
        _, _, offset, size = next(export for export in self.exports if export[:2] == (class_name, name))
        reader = Reader(self.data[offset:offset + size])
        reader.take(4)  # net index
        while True:
            property_name = self.read_name(reader)
            if property_name == "none":
                raise ValueError(f"{name}: no RawData property")
            kind = self.read_name(reader)
            length, _ = reader.unpack("<ii")
            if kind == "boolproperty":
                reader.take(1)
                continue
            if kind in ("byteproperty", "structproperty"):
                self.read_name(reader)
            value = reader.take(length)
            if property_name == "rawdata":
                return value[4:4 + struct.unpack_from("<i", value)[0]]
