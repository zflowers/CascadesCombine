import json


def iter_json_object(source_file, path):
    """Yield members of a top-level JSON object while retaining only one value."""
    decoder = json.JSONDecoder()
    buffer = ""
    position = 0
    eof = False

    def fill():
        nonlocal buffer, eof
        chunk = source_file.read(1024 * 1024)
        if chunk:
            buffer += chunk
        else:
            eof = True

    def skip_whitespace():
        nonlocal position
        while True:
            while position < len(buffer) and buffer[position].isspace():
                position += 1
            if position < len(buffer) or eof:
                return
            fill()

    def decode_at_position():
        nonlocal position
        while True:
            try:
                value, position = decoder.raw_decode(buffer, position)
                return value
            except json.JSONDecodeError as error:
                if eof:
                    raise ValueError(f"{path}: invalid JSON: {error}") from error
                fill()

    skip_whitespace()
    if position == len(buffer):
        raise ValueError(f"{path}: expected the top-level JSON value to be an object")
    if buffer[position] != "{":
        raise ValueError(f"{path}: expected the top-level JSON value to be an object")
    position += 1
    first_member = True

    while True:
        if position > 0:
            buffer = buffer[position:]
            position = 0
        skip_whitespace()
        if position == len(buffer):
            raise ValueError(f"{path}: invalid JSON: unexpected end of file")

        delimiter = buffer[position]
        if delimiter == "}" and first_member:
            position += 1
            break
        if not first_member:
            if delimiter == "}":
                position += 1
                break
            if delimiter != ",":
                raise ValueError(f"{path}: invalid JSON: expected ',' or '}}'")
            position += 1
            skip_whitespace()
        if position == len(buffer) or buffer[position] != '"':
            raise ValueError(f"{path}: invalid JSON: expected a string key")

        bin_name = decode_at_position()
        if not isinstance(bin_name, str):
            raise ValueError(f"{path}: expected each bin name to be a string")
        skip_whitespace()
        if position == len(buffer) or buffer[position] != ":":
            raise ValueError(f"{path}: invalid JSON: expected ':' after a bin name")
        position += 1
        skip_whitespace()
        samples = decode_at_position()
        if not isinstance(samples, dict):
            raise ValueError(f"{path}: expected each bin name to map to a sample object")

        first_member = False
        yield bin_name, samples

    skip_whitespace()
    while position == len(buffer) and not eof:
        fill()
        skip_whitespace()
    if position != len(buffer):
        raise ValueError(f"{path}: invalid JSON: unexpected data after the top-level object")
