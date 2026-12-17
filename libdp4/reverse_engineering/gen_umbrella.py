#!/usr/bin/env python3
"""Rewrite the effect include block of src/dp4.h from tests/dp4_effects.h."""

import re
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
EFFECTS = ROOT / "tests" / "dp4_effects.h"
UMBRELLA = ROOT / "src" / "dp4.h"
BEGIN = "/* effects:begin (reverse_engineering/gen_umbrella.py) */\n"
END = "/* effects:end */\n"
NOT_LIBRARY = {"selftest"}


def effect_names() -> list[str]:
    text = EFFECTS.read_text()
    macro = text[text.index("#define DP4_EFFECTS(X)") :]
    names = re.findall(r"X\((\w+)\)", macro.split("\n\n")[0])
    return sorted(name for name in names if name not in NOT_LIBRARY)


def main() -> None:
    text = UMBRELLA.read_text()
    block = "".join(
        f'#include "dp4_{name}.h"\n#include "dp4_{name}_setup.h"\n'
        for name in effect_names()
    )
    if BEGIN in text:
        start = text.index(BEGIN)
        end = text.index(END) + len(END)
    else:
        start = text.index('#include "dp4_rumble.h"')
        end = text.index('#include "dp4_rumble_setup.h"\n') + len(
            '#include "dp4_rumble_setup.h"\n'
        )
    UMBRELLA.write_text(text[:start] + BEGIN + block + END + text[end:])


if __name__ == "__main__":
    main()
