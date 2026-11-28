"""Gera apps/desktop/src/iso-639-2.ts a partir da lista ISO do mkvtoolnix."""
from __future__ import annotations

import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
SRC = ROOT / "native/mkvtoolnix/src/common/iso639_language_list.cpp"
OUT = ROOT / "apps/desktop/src/iso-639-2.ts"

PT = {
    "aar": "Afar", "abk": "Abecásio", "afr": "Africâner", "aka": "Akan", "amh": "Amárico",
    "ara": "Árabe", "arg": "Aragonês", "asm": "Assamês", "ava": "Avárico", "ave": "Avéstico",
    "aym": "Aimará", "aze": "Azeri", "bak": "Bashkir", "bam": "Bambara", "bel": "Bielorrusso",
    "ben": "Bengali", "bis": "Bislamá", "bod": "Tibetano", "bos": "Bósnio", "bre": "Bretão",
    "bul": "Búlgaro", "cat": "Catalão", "ces": "Tcheco", "cha": "Chamorro", "che": "Checheno",
    "chu": "Eslavo eclesiástico", "chv": "Tchuvache", "cor": "Córnico", "cos": "Corso",
    "cre": "Cree", "cym": "Galês", "dan": "Dinamarquês", "deu": "Alemão", "div": "Divehi",
    "dzo": "Dzonga", "ell": "Grego", "eng": "Inglês", "epo": "Esperanto", "est": "Estoniano",
    "eus": "Basco", "ewe": "Ewe", "fao": "Feroês", "fas": "Persa", "fij": "Fijiano",
    "fin": "Finlandês", "fra": "Francês", "fry": "Frísio ocidental", "ful": "Fula",
    "gla": "Gaélico escocês", "gle": "Irlandês", "glg": "Galego", "glv": "Manês",
    "grn": "Guarani", "guj": "Guzerate", "hat": "Haitiano", "hau": "Hauçá", "heb": "Hebraico",
    "her": "Hereró", "hin": "Hindi", "hmo": "Hiri Motu", "hrv": "Croata", "hun": "Húngaro",
    "hye": "Armênio", "ibo": "Igbo", "ido": "Ido", "iii": "Yi de Sichuan", "iku": "Inuctitut",
    "ile": "Interlíngua ocidental", "ina": "Interlíngua", "ind": "Indonésio", "ipk": "Inupiaque",
    "isl": "Islandês", "ita": "Italiano", "jav": "Javanês", "jpn": "Japonês", "kal": "Groenlandês",
    "kan": "Canarês", "kas": "Caxemira", "kat": "Georgiano", "kau": "Kanuri", "kaz": "Cazaque",
    "khm": "Khmer", "kik": "Quicuio", "kin": "Quiniaruanda", "kir": "Quirguiz", "kom": "Komi",
    "kon": "Congolês", "kor": "Coreano", "kua": "Cuanhama", "kur": "Curdo", "lao": "Laosiano",
    "lat": "Latim", "lav": "Letão", "lim": "Limburguês", "lin": "Lingala", "lit": "Lituano",
    "ltz": "Luxemburguês", "lub": "Luba-catanga", "lug": "Luganda", "mah": "Marshallês",
    "mal": "Malaiala", "mar": "Marata", "mkd": "Macedônio", "mlg": "Malgaxe", "mlt": "Maltês",
    "mon": "Mongol", "mri": "Maori", "msa": "Malaio", "mya": "Birmanês", "nau": "Nauruano",
    "nav": "Navajo", "nbl": "Ndebele do sul", "nde": "Ndebele do norte", "ndo": "Ovambo",
    "nep": "Nepalês", "nld": "Holandês", "nno": "Norueguês nynorsk", "nob": "Norueguês bokmål",
    "nor": "Norueguês", "nya": "Nianja", "oci": "Occitano", "oji": "Ojibwa", "ori": "Oriá",
    "orm": "Oromo", "oss": "Osseta", "pan": "Panjabi", "pli": "Páli", "pol": "Polonês",
    "por": "Português", "pus": "Pachto", "que": "Quíchua", "roh": "Romanche", "ron": "Romeno",
    "run": "Rundi", "rus": "Russo", "sag": "Sango", "san": "Sânscrito", "sin": "Cingalês",
    "slk": "Eslovaco", "slv": "Esloveno", "sme": "Sami do norte", "smo": "Samoano",
    "sna": "Xona", "snd": "Sindi", "som": "Somali", "sot": "Soto do sul", "spa": "Espanhol",
    "sqi": "Albanês", "srd": "Sardo", "srp": "Sérvio", "ssw": "Suázi", "sun": "Sundanês",
    "swa": "Suaíli", "swe": "Sueco", "tah": "Taitiano", "tam": "Tâmil", "tat": "Tártaro",
    "tel": "Telugo", "tgk": "Tadjique", "tgl": "Tagalo", "tha": "Tailandês", "tir": "Tigrínia",
    "ton": "Tonganês", "tsn": "Tsuana", "tso": "Tsonga", "tuk": "Turcomeno", "tur": "Turco",
    "twi": "Twi", "uig": "Uigur", "ukr": "Ucraniano", "urd": "Urdu", "uzb": "Uzbeque",
    "ven": "Venda", "vie": "Vietnamita", "vol": "Volapuque", "wln": "Valão", "wol": "Uolofe",
    "xho": "Xhosa", "yid": "Iídiche", "yor": "Iorubá", "zha": "Zhuang", "zho": "Chinês",
    "zul": "Zulu", "fil": "Filipino", "ceb": "Cebuano", "haw": "Havaiano", "hil": "Hiligaynon",
    "hmn": "Hmong", "ilo": "Ilocano", "pam": "Pampango", "pap": "Papiamento", "tpi": "Tok Pisin",
    "war": "Waray", "yue": "Cantonês", "cmn": "Mandarim",
}

SPECIAL = {"und", "mul", "zxx", "mis"}
EN_CLEAN = {
    "ell": "Greek",
    "gre": "Greek",
}


def unescape(name: str) -> str:
    return name.replace('\\"', '"').replace("\\\\", "\\")


def clean_en(name: str, code: str) -> str:
    if code in EN_CLEAN:
        return EN_CLEAN[code]
    name = unescape(name)
    name = re.sub(r"\s*\(modern, 1453-\)$", "", name)
    name = re.sub(r"\s*\(macrolanguage\)$", "", name)
    return name


def main() -> None:
    text = SRC.read_text(encoding="utf-8")
    pat = re.compile(
        r'\{\s*"((?:\\.|[^"\\])*)"\s*,\s*"([a-z]{3})"\s*,\s*"([a-z]*)"\s*,\s*"([a-z]*)"\s*,\s*(true|false)\s*,\s*(true|false)\s*\}'
    )
    seen: dict[str, tuple[str, str, str]] = {}
    aliases: dict[str, str] = {}
    for name, bibliographic, alpha2, terminology, iso2, deprecated in pat.findall(text):
        if iso2 != "true" or deprecated != "true" and False:
            pass
        if iso2 != "true" or deprecated == "true":
            continue
        code = terminology or bibliographic
        if bibliographic in SPECIAL or code in SPECIAL:
            continue
        low = unescape(name).lower()
        if "languages" in low or low.endswith("(other)") or "macrolanguage" in low:
            continue
        if terminology and terminology != bibliographic:
            aliases[bibliographic] = terminology
        if alpha2:
            aliases[alpha2] = code
        if code not in seen:
            seen[code] = (clean_en(name, code), alpha2, code)

    items = []
    for code, (en, _alpha2, _) in seen.items():
        pt = PT.get(code, en)
        items.append((code, pt, en))
    items.sort(key=lambda row: (row[1].casefold(), row[0]))

    lines = [
        "/** ISO 639-2/T (alpha-3), o código de idioma do Matroska/FFmpeg.",
        " *  Extraído da lista ISO do mkvtoolnix; nomes em PT para busca no dropdown.",
        " */",
        "export type IsoLanguage = { code: string; pt: string; en: string };",
        "",
        "export const ISO_639_2: IsoLanguage[] = [",
    ]
    for code, pt, en in items:
        lines.append(f"  {{ code: {code!r}, pt: {pt!r}, en: {en!r} }},")
    lines.append("];")
    lines.append("")
    lines.append("export const ISO_639_2_ALIASES: Record<string, string> = {")
    for src, dest in sorted(aliases.items()):
        if src != dest:
            lines.append(f"  {src!r}: {dest!r},")
    lines.append("};")
    lines.append("")
    lines.append("const byCode = new Map(ISO_639_2.map((item) => [item.code, item]));")
    lines.append("")
    lines.append("export function isoLanguage(code: string): IsoLanguage | undefined {")
    lines.append("  const key = ISO_639_2_ALIASES[code] ?? code;")
    lines.append("  return byCode.get(key);")
    lines.append("}")
    lines.append("")
    lines.append("export function isoLanguages(locale: \"pt\" | \"en\"): IsoLanguage[] {")
    lines.append("  const key = locale === \"en\" ? \"en\" : \"pt\";")
    lines.append("  return [...ISO_639_2].sort((a, b) => a[key].localeCompare(b[key], locale === \"en\" ? \"en\" : \"pt-BR\"));")
    lines.append("}")
    lines.append("")
    OUT.write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(f"wrote {OUT} ({len(items)} languages, {len(aliases)} aliases)")


if __name__ == "__main__":
    main()
