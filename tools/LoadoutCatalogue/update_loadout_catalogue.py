#!/usr/bin/env python3
"""Refreshes the shared item, talent and card catalogue.

Device ids and in-game names come from loadout_devices.json because the wiki
does not publish ids. An entry's optional "wiki" field names it where the wiki
spells it differently. Descriptions come from paladins.fandom.com. Icons are
not embedded: the table names the texture in the installed game's packages that
products load at runtime, so the script needs the game installed. It
finds talent and card art in the champion UI packages through the icon name in
the game's item database; an entry's optional "art" field names the texture
where that name is stale. Shop item art is the frame of the item card movie
that the item database names. The script writes the generated C++ table to
runtime/src/Game/LoadoutCatalogueData.inc. It needs Python 3.9+ and curl, which
ships with Windows 10 and macOS.

Usage: python update_loadout_catalogue.py [--game <ChaosGame folder>]
"""

import argparse
import html
import json
import os
import re
import subprocess
import sys
import urllib.parse
from pathlib import Path

import paladins_game_files

REPOSITORY_ROOT = Path(__file__).resolve().parents[2]
DEVICES_FILE = Path(__file__).resolve().parent / "loadout_devices.json"
OUTPUT_FILE = REPOSITORY_ROOT / "runtime" / "src" / "Game" / "LoadoutCatalogueData.inc"
DEFAULT_GAME_DIRECTORY = os.environ.get("PALADINS_GAME", r"C:\Program Files (x86)\Steam\steamapps\common\Paladins\ChaosGame")

WIKI = "https://paladins.fandom.com"
API = WIKI + "/api.php"
USER_AGENT = "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/126.0 Safari/537.36"
# The in-match UI package that holds the item card movie.
ITEM_CARD_PACKAGE = "GameUI_SF"
ITEM_CATEGORIES = ("Defense", "Utility", "Healing", "Offense")
ITEM_LEVELS = 3
BATCH_SIZE = 50
TYPOGRAPHIC_PUNCTUATION = str.maketrans({"\u2018": "'", "\u2019": "'", "\u201c": '"', "\u201d": '"', "\u2013": "-", "\u2014": "-", "\u2026": "...", "\u00a0": " ", "\u2192": "->", "\u279e": "->"})


def request(url):
    # The wiki's CDN rejects Python's TLS client but accepts curl. It also
    # requires a browser user agent and a wiki referer.
    command = ["curl", "--silent", "--show-error", "--fail", "--location", "--retry", "3", "--max-time", "60", "--user-agent", USER_AGENT, "--referer", WIKI + "/", url]
    result = subprocess.run(command, capture_output=True)
    if result.returncode != 0:
        raise RuntimeError(f"request failed: {url}: {result.stderr.decode(errors='replace').strip()}")
    return result.stdout


def query(**parameters):
    parameters.update(format="json", formatversion="2")
    return json.loads(request(API + "?" + urllib.parse.urlencode(parameters)))


def page_texts(titles):
    """Returns {requested title: wikitext}, following redirects."""
    texts = {}
    titles = list(dict.fromkeys(titles))
    for start in range(0, len(titles), BATCH_SIZE):
        batch = titles[start:start + BATCH_SIZE]
        result = query(action="query", prop="revisions", rvprop="content", rvslots="main", redirects="1", titles="|".join(batch))["query"]
        resolved = {title: title for title in batch}
        for step in result.get("normalized", []) + result.get("redirects", []):
            for title, target in resolved.items():
                if target == step["from"]:
                    resolved[title] = step["to"]
        content = {page["title"]: page["revisions"][0]["slots"]["main"]["content"] for page in result["pages"] if "revisions" in page}
        for title, target in resolved.items():
            if target in content:
                texts[title] = content[target]
    return texts


def strip_templates(text):
    """Removes {{...}} templates, keeping the argument of single-argument formatting templates."""
    output = []
    index = 0
    while index < len(text):
        if text.startswith("{{", index):
            depth = 0
            end = index
            while end < len(text):
                if text.startswith("{{", end):
                    depth += 1
                    end += 2
                elif text.startswith("}}", end):
                    depth -= 1
                    end += 2
                    if depth == 0:
                        break
                else:
                    end += 1
            parts = split_top_level(text[index + 2:end - 2])
            if len(parts) == 2 and "=" not in parts[1]:
                output.append(parts[1])
            index = end
        else:
            output.append(text[index])
            index += 1
    return "".join(output)


def clean_wikitext(text):
    text = re.sub(r"<!--.*?-->", "", text, flags=re.S)
    text = re.sub(r"<ref[^>]*?/>|<ref[^>]*>.*?</ref>", "", text, flags=re.S | re.I)
    text = text.replace("{{!}}", "|")
    text = re.sub(r"\{\{\s*space\s*\}\}", " ", text, flags=re.I)
    text = strip_templates(text)
    text = re.sub(r"\[\[(?:File|Image):[^\]]*\]\]", "", text, flags=re.I)
    text = re.sub(r"\[\[[^\]|]*\|([^\]]*)\]\]", r"\1", text)
    text = re.sub(r"\[\[([^\]]*)\]\]", r"\1", text)
    text = re.sub(r"<br\s*/?>", "\n", text, flags=re.I)
    text = re.sub(r"<[^>]+>", "", text)
    text = text.replace("'''", "").replace("''", "")
    text = html.unescape(text)
    # The overlay font only covers ASCII punctuation.
    text = text.translate(TYPOGRAPHIC_PUNCTUATION)
    # Card values are written {value at level 1|change per level}; drop digit grouping.
    text = re.sub(r"\{([^{}|]*)\|([^{}]*)\}", lambda match: "{" + match.group(1).replace(",", "").strip() + "|" + match.group(2).replace(",", "").strip() + "}", text)
    lines = [re.sub(r"[ \t]+", " ", line).strip() for line in text.splitlines()]
    return "\n".join(line for line in lines if line)


def has_unknown_braces(text):
    remainder = re.sub(r"\{-?\d+(?:\.\d+)?\|-?\d+(?:\.\d+)?\}", "", text)
    return "{" in remainder or "}" in remainder


def split_top_level(text):
    """Splits template parameters on '|' outside nested links and templates."""
    parts = []
    depth = 0
    start = 0
    index = 0
    while index < len(text):
        pair = text[index:index + 2]
        if pair in ("{{", "[["):
            depth += 1
            index += 2
        elif pair in ("}}", "]]"):
            depth -= 1
            index += 2
        elif text[index] == "|" and depth == 0:
            parts.append(text[start:index])
            index += 1
            start = index
        else:
            index += 1
    parts.append(text[start:])
    return parts


def templates(text, name):
    """Yields the named parameters of every {{name ...}} call."""
    for match in re.finditer(r"\{\{\s*" + re.escape(name) + r"\s*\|", text):
        depth = 0
        index = match.start()
        while index < len(text):
            if text.startswith("{{", index):
                depth += 1
                index += 2
            elif text.startswith("}}", index):
                depth -= 1
                index += 2
                if depth == 0:
                    break
            else:
                index += 1
        parameters = {}
        for part in split_top_level(text[match.start() + 2:index - 2])[1:]:
            key, separator, value = part.partition("=")
            if separator:
                parameters[key.strip().lower()] = value.strip()
        yield parameters


def champion_page_texts(champions):
    """Like page_texts, but finds pages whose title differs from the in-game name only in case."""
    texts = page_texts(champions)
    for champion in champions:
        if champion in texts:
            continue
        titles = query(action="opensearch", search=champion, limit="10")[1]
        title = next((title for title in titles if title.lower() == champion.lower()), None)
        if title:
            texts[champion] = page_texts([title]).get(title)
    return {champion: text for champion, text in texts.items() if text}


def normalize(name):
    return re.sub(r"[^a-z0-9]", "", name.lower())


def shop_items():
    """Returns {item page title: category} for the current item shop."""
    text = page_texts(["Items"])["Items"]
    shop = text.split("==List of Items==", 1)[1].split("==Removed Items==", 1)[0]
    items = {}
    for category, body in re.findall(r"===\s*([^=]+?)\s*===(.*?)(?====|\Z)", shop, flags=re.S):
        if category not in ITEM_CATEGORIES:
            raise RuntimeError(f"unexpected item category on the wiki: {category}")
        for title in re.findall(r"\[\[File:[^|\]]+\|[^\]]*?link=([^|\]]+)\]\]", body):
            items[title.strip()] = category
    return items


def item_tiers(text, title):
    # The tier table is the first table with an Effect column; not every page
    # puts it under a Tiers heading.
    tables = [table for table in re.findall(r"\{\|(.*?)\n\|\}", text, flags=re.S) if re.search(r"^!.*\bEffect\s*$", table, flags=re.M)]
    if not tables:
        raise RuntimeError(f"{title}: the wiki page has no tier table")
    table = tables[0]
    effects = []
    for row in table.split("|-")[1:]:
        cells = [line[1:].strip() for line in row.strip().splitlines() if line.startswith("|") and not line.startswith("|}")]
        if len(cells) >= 3:
            effects.append(clean_wikitext(cells[2]))
    if len(effects) != ITEM_LEVELS:
        raise RuntimeError(f"{title}: expected {ITEM_LEVELS} tiers, found {len(effects)}")
    return effects


def champion_talents(text):
    talents = {}
    for parameters in templates(text, "Talents"):
        name = clean_wikitext(parameters.get("name", ""))
        if name and parameters.get("image"):
            talents[normalize(name)] = (name, parameters["image"], clean_wikitext(parameters.get("description", "")))
    return talents


def wiki_cards():
    """Returns {(champion, card): (name, icon file, description)} with normalized keys."""
    titles = []
    parameters = dict(action="query", list="categorymembers", cmtitle="Category:Cards", cmnamespace="0", cmlimit="500")
    while True:
        result = query(**parameters)
        titles += [member["title"] for member in result["query"]["categorymembers"]]
        if "continue" not in result:
            break
        parameters.update(result["continue"])
    cards = {}
    for text in page_texts(titles).values():
        for card in templates(text, "CardsOB67"):
            name = clean_wikitext(card.get("name", ""))
            if name and card.get("champion") and card.get("image"):
                cards[(normalize(card["champion"]), normalize(name))] = (name, card["image"], clean_wikitext(card.get("description", "")))
    return cards


def game_art(game_directory, devices):
    """Returns ({device id: (package, texture)}, problems) for (device, kind) pairs."""
    cooked = game_directory / "CookedPCConsole"
    icons = paladins_game_files.item_icons(cooked / "assembly.dat")
    item_cards = paladins_game_files.item_card_textures(paladins_game_files.Package(cooked / f"{ITEM_CARD_PACKAGE}.upk"))
    packages = {path.name.lower().removesuffix("_ui_assets_sf.upk"): path for path in cooked.glob("*_UI_ASSETS_SF.upk")}
    package_textures = {}
    art = {}
    problems = []
    for device, kind in devices:
        icon, frame = icons.get(device["id"], ("", 0))
        if kind == "item":
            if frame in item_cards:
                art[device["id"]] = (ITEM_CARD_PACKAGE, item_cards[frame])
            else:
                problems.append(f"art {device['id']} {device['name']}: icon {icon or '?'} has no item card frame")
            continue

        # Database names read <Kind>_<Champion>_<Art>, often with an older kind
        # (Card_, CardArt_) and a different champion name than the texture's.
        prefix = "talent" if kind == "talent" else "ca"
        database_name = icon.lower()
        parts = database_name.split("_", 2)
        internal = parts[1] if len(parts) == 3 else ""
        champion = normalize(device["champion"])
        if "art" in device:
            candidates = [device["art"]]
        else:
            candidates = [database_name] + [f"{prefix}_{name}_{art}" for name in (internal, champion) for art in (parts[-1], normalize(device["name"]))]
        for name in dict.fromkeys((internal, champion)):
            if name not in packages:
                continue
            if name not in package_textures:
                package_textures[name] = paladins_game_files.Package(packages[name]).texture_names
            texture = next((candidate for candidate in candidates if candidate in package_textures[name]), None)
            if texture:
                art[device["id"]] = (packages[name].stem, texture)
                break
        else:
            problems.append(f"art {device['id']} {device['champion']} {device['name']}: no game texture among {', '.join(candidates)}")
    return art, problems


def cpp_string(text):
    """Escapes UTF-8 text as a narrow literal that MSVC reads the same in any code page."""
    output = []
    for byte in text.encode("utf-8"):
        character = chr(byte)
        if character == "\\":
            output.append("\\\\")
        elif character == '"':
            output.append('\\"')
        elif character == "\n":
            output.append("\\n")
        elif 0x20 <= byte < 0x7F:
            output.append(character)
        else:
            output.append(f"\\{byte:03o}")
    return '"' + "".join(output) + '"'


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--game", type=Path, default=Path(DEFAULT_GAME_DIRECTORY), help="the game's ChaosGame folder (default: PALADINS_GAME or the Steam location)")
    arguments = parser.parse_args()

    devices = json.loads(DEVICES_FILE.read_text(encoding="utf-8"))
    entries = []
    problems = []

    print("Finding item, talent and card art in the game...")
    art, art_problems = game_art(arguments.game, [(device, kind) for kind, key in (("item", "items"), ("talent", "talents"), ("card", "cards")) for device in devices[key]])
    problems += art_problems

    print("Reading the item shop...")
    shop = shop_items()
    shop_by_name = {normalize(title): title for title in shop}
    item_pages = page_texts(list(shop))
    for device in devices["items"]:
        title = shop_by_name.get(normalize(device.get("wiki", device["name"])))
        if not title or title not in item_pages:
            problems.append(f"item {device['id']} {device['name']}: not in the wiki item shop")
            continue
        package, texture = art.get(device["id"], ("", ""))
        entries.append((device["id"], f"WOLPER_LOADOUT_ITEM({device['id']}, {shop[title]}, {cpp_string(device['name'])}, {cpp_string(package)}, {cpp_string(texture)}, " + ", ".join(cpp_string(effect) for effect in item_tiers(item_pages[title], title)) + ")"))
    listed = {normalize(device.get("wiki", device["name"])) for device in devices["items"]}
    problems += [f"wiki item {title}: no device id in {DEVICES_FILE.name}" for title in shop if normalize(title) not in listed]

    print("Reading champion talents...")
    champion_pages = champion_page_texts(sorted({device["champion"] for device in devices["talents"]}))
    talents_by_champion = {champion: champion_talents(text) for champion, text in champion_pages.items()}
    for device in devices["talents"]:
        talents = talents_by_champion.get(device["champion"])
        if talents is None:
            problems.append(f"talent {device['id']} {device['champion']} {device['name']}: champion page not found")
            continue
        talent = talents.pop(normalize(device.get("wiki", device["name"])), None)
        if not talent:
            problems.append(f"talent {device['id']} {device['champion']} {device['name']}: not on the champion page")
            continue
        _, _, description = talent
        package, texture = art.get(device["id"], ("", ""))
        entries.append((device["id"], f"WOLPER_LOADOUT_TALENT({device['id']}, {cpp_string(device['champion'])}, {cpp_string(device['name'])}, {cpp_string(package)}, {cpp_string(texture)}, {cpp_string(description)})"))
    for champion, talents in sorted(talents_by_champion.items()):
        problems += [f"wiki talent {champion} {name}: no device id in {DEVICES_FILE.name}" for name, _, _ in talents.values()]

    print("Reading champion cards...")
    cards = wiki_cards()
    for device in devices["cards"]:
        card = cards.pop((normalize(device["champion"]), normalize(device.get("wiki", device["name"]))), None)
        if not card:
            problems.append(f"card {device['id']} {device['champion']} {device['name']}: not found on the wiki")
            continue
        _, _, description = card
        if has_unknown_braces(description):
            problems.append(f"card {device['id']} {device['champion']} {device['name']}: unexpected value notation: {description}")
        package, texture = art.get(device["id"], ("", ""))
        entries.append((device["id"], f"WOLPER_LOADOUT_CARD({device['id']}, {cpp_string(device['champion'])}, {cpp_string(device['name'])}, {cpp_string(package)}, {cpp_string(texture)}, {cpp_string(description)})"))
    problems += [f"wiki card {champion} {name}: no device id in {DEVICES_FILE.name}" for (champion, _), (name, _, _) in sorted(cards.items())]

    entries.sort()
    lines = [
        "// Generated by tools/LoadoutCatalogue/update_loadout_catalogue.py from the Paladins Wiki",
        "// (paladins.fandom.com, CC BY-SA). Do not edit by hand.",
        "// WOLPER_LOADOUT_ITEM(id, category, name, game package, art texture, level 1, level 2, level 3)",
        "// WOLPER_LOADOUT_TALENT(id, champion, name, game package, art texture, description)",
        "// WOLPER_LOADOUT_CARD(id, champion, name, game package, art texture, description with {level 1 value|change per level})",
    ] + [line for _, line in entries]
    OUTPUT_FILE.write_text("\n".join(lines) + "\n", encoding="ascii", newline="\n")
    print(f"Wrote {len(entries)} entries to {OUTPUT_FILE.relative_to(REPOSITORY_ROOT)}.")

    for problem in problems:
        print("warning: " + problem, file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
