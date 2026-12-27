#!/usr/bin/env python3
"""Converts a Markdown document of the project to PDF.

    tools/docs/build_pdf.py [SOURCE.md] [OUTPUT.pdf]

Default: docs/architecture.md to docs/architecture.pdf. Mermaid draws the diagrams, pandoc
assembles the page, and Chrome or Chromium prints it.

Needs pandoc, Node.js (npx) and Chrome or Chromium. The variable CHROME selects a browser.
"""

import argparse
import json
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent.parent
STYLE = pathlib.Path(__file__).resolve().parent / "style.css"
MERMAID = "@mermaid-js/mermaid-cli@11.4.2"
BROWSERS = ("google-chrome", "google-chrome-stable", "chromium", "chromium-browser")


def find_program(names, purpose):
    for name in names:
        if found := shutil.which(name):
            return found
    sys.exit(f"{purpose} is required: install one of {', '.join(names)}.")


def run(command, **options):
    """Runs a program. Its output is only displayed after a failure."""
    result = subprocess.run([str(item) for item in command], capture_output=True, text=True, check=False, **options)
    if result.returncode != 0:
        sys.exit(f"{command[0]} failed:\n{result.stdout}{result.stderr}")


def draw_diagrams(text, browser, work):
    """Replaces every Mermaid block by an SVG image."""
    if "```mermaid" not in text:
        return text
    npx = find_program(["npx"], "Node.js")
    (work / "puppeteer.json").write_text(json.dumps({"executablePath": browser}), encoding="utf-8")
    (work / "mermaid.json").write_text(json.dumps({
        "theme": "neutral",
        "fontFamily": "Noto Sans, DejaVu Sans, sans-serif",
        "themeVariables": {"fontSize": "15px"},
        "flowchart": {"curve": "basis"},
    }), encoding="utf-8")
    (work / "document.md").write_text(text, encoding="utf-8")
    environment = dict(os.environ, PUPPETEER_SKIP_DOWNLOAD="1")
    run([npx, "--yes", MERMAID, "--quiet", "-p", work / "puppeteer.json", "-c", work / "mermaid.json",
         "-i", work / "document.md", "-o", work / "drawn.md"], env=environment)
    drawn = (work / "drawn.md").read_text(encoding="utf-8")
    expected, actual = text.count("```mermaid"), drawn.count("![diagram]")
    if expected != actual:
        sys.exit(f"{actual} diagrams were drawn, and {expected} were expected.")
    return re.sub(r"!\[diagram\]\(([^)]+)\)", r"![](\1){.diagram}", drawn)


def convert(source, output):
    pandoc = find_program(["pandoc"], "pandoc")
    browser = os.environ.get("CHROME") or find_program(BROWSERS, "Chrome or Chromium")
    # A browser installed as a snap cannot read the hidden or temporary directories.
    with tempfile.TemporaryDirectory(prefix="usk-pdf-") as directory:
        work = pathlib.Path(directory)
        # Links between the documents have no meaning in a single file.
        text = re.sub(r"\[([^\]]+)\]\((?!https?:|images/|#)[^)]+\.md(?:#[^)]*)?\)", r"\1",
                      source.read_text(encoding="utf-8"))
        text = draw_diagrams(text, browser, work)
        (work / "final.md").write_text(text, encoding="utf-8")
        if (source.parent / "images").is_dir():
            shutil.copytree(source.parent / "images", work / "images")
        run([pandoc, work / "final.md", "--from", "markdown+gfm_auto_identifiers", "--to", "html5", "--standalone",
             "--toc", "--toc-depth", "2", "--css", STYLE.as_uri(), "--metadata", "lang=en-US",
             "-o", work / "document.html"])
        printed = work / "document.pdf"
        run([browser, "--headless=new", "--disable-gpu", "--no-pdf-header-footer", "--allow-file-access-from-files",
             f"--user-data-dir={work / 'profile'}", f"--print-to-pdf={printed}", (work / "document.html").as_uri()])
        if not printed.is_file() or printed.read_bytes()[:5] != b"%PDF-":
            sys.exit("The browser did not create the PDF.")
        shutil.copyfile(printed, output)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("source", nargs="?", type=pathlib.Path, default=ROOT / "docs" / "architecture.md")
    parser.add_argument("output", nargs="?", type=pathlib.Path)
    options = parser.parse_args()
    source = options.source.resolve()
    if not source.is_file():
        parser.error(f"{source} does not exist")
    output = (options.output or source.with_suffix(".pdf")).resolve()
    convert(source, output)
    print(output)


if __name__ == "__main__":
    main()
