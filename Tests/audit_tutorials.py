"""Check tutorial navigation, English code comments, names, and copied examples."""

import ast
import re
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
HAN = re.compile(r"[\u3400-\u9fff]")
STALE_NAMES = re.compile(
    r"\b(?:Dht11Task|LcdTask|UartTask|UI_DrawStatic|q_sensor2display|"
    r"q_sensor2uart|uartTaskHandle|g_latest|BSP_ADC_YoMillivolt|HAL_ADC_mspInit)\b"
)


def code_blocks(path):
    active = False
    kind = ""
    lines = []
    for line in path.read_text(encoding="utf-8").splitlines():
        line = re.sub(r"^\s*> ?", "", line)
        match = re.match(r"^\s*```(.*)$", line)
        if match:
            if active:
                yield kind, "\n".join(lines)
                lines = []
            else:
                kind = match[1].strip()
            active = not active
        elif active:
            lines.append(line)
    if active:
        raise AssertionError(f"Unclosed Markdown fence: {path}")


def check_english_comments(code, kind, label):
    if kind in ("c", "h", "cpp", "ld", "cmake"):
        comments = re.findall(r"/\*.*?\*/|//[^\n]*", code, re.S)
        if kind == "cmake":
            comments += re.findall(r"#[^\n]*", code)
    elif kind in ("python", "py", "powershell", "bash", "sh"):
        comments = re.findall(r"#[^\n]*", code)
    else:
        return
    assert not any(HAN.search(comment) for comment in comments), f"Non-English comment: {label}"


def main():
    documents = list((ROOT / "Docs").glob("*.md")) + [ROOT / "README.md"]
    documents += list((ROOT / "Lessons").rglob("*.md")) + list((ROOT / "Tests").glob("*.md"))
    for path in documents:
        text = path.read_text(encoding="utf-8")
        assert STALE_NAMES.search(text) is None, f"Stale name in {path}"
        for kind, code in code_blocks(path):
            check_english_comments(code, kind, str(path))
        for target in re.findall(r"\]\(([^)]+)\)", text):
            if target.startswith(("http:", "https:", "#")) or ":/" in target:
                continue
            target = target.split("#")[0].strip("<>")
            assert (path.parent / target).exists(), f"Broken link: {path}: {target}"

    source_files = list((ROOT / "Lessons").rglob("*.c")) + list((ROOT / "Lessons").rglob("*.h"))
    source_files += list((ROOT / "Core/BSP").glob("*.c")) + list((ROOT / "Core/BSP").glob("*.h"))
    source_files += [ROOT / "Core/Src/main.c", ROOT / "Third_Party/FreeRTOS/FreeRTOSConfig.h"]
    for path in source_files:
        text = path.read_text(encoding="utf-8")
        assert STALE_NAMES.search(text) is None, f"Stale source name: {path}"
        check_english_comments(text, "c", str(path))
        assert re.search(r"#(?:ifndef|define)\s+__\w+_H\b", text) is None, f"Reserved guard: {path}"

    s4 = next((ROOT / "Docs").glob("LEARN_S4_*.md"))
    s4_blocks = [code.strip() for kind, code in code_blocks(s4) if kind == "c"]
    for name in ("bsp_adc.c", "bsp_adc.h", "dht11.c", "dht11.h"):
        assert (ROOT / "Core/BSP" / name).read_text(encoding="utf-8").strip() in s4_blocks, name
    for path in list((ROOT / "Lessons").rglob("*.py")) + list((ROOT / "Tests").glob("*.py")):
        ast.parse(path.read_text(encoding="utf-8"), filename=str(path))

    main_source = (ROOT / "Core/Src/main.c").read_text(encoding="utf-8")
    for x, y, text in re.findall(r'LCD_ShowString\((\d+)U?,\s*(\d+)U?,\s*"([^"\n]*)"', main_source):
        assert int(x) + len(text) * 16 <= 240 and int(y) + 24 <= 320, f"LCD overflow: {text}"
    print(f"PASS: {len(documents)} documents, {len(source_files)} source files, links/comments/names/code sync")


if __name__ == "__main__":
    main()
