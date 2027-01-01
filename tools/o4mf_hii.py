"""O4M Setup REF3 and the native, in-memory fan speed form."""
from pathlib import Path
from struct import pack
from uuid import UUID

BUILD = Path(__file__).resolve().parents[1] / "uefi/build"
DRIVER = UUID("631c6e39-b001-4778-9b48-d152cc45639e").bytes_le
FORMSET = UUID("83c162ea-928a-4620-8ae6-884d3ae67db4").bytes_le
SETUP_CLASS = UUID("93039971-8545-4b04-b45e-32eb8326040e").bytes_le
LINK_ID = 0x4100
POPUP_LABELS = {"en-US": "Custom Fan Curve", "fr-FR": "Courbe de ventilation", "zh-chs": "自定义风扇曲线"}
POPUP_TOKEN = 2382
OEM_FORMSET = UUID("7b59104a-c00d-4158-87ff-f04d6396a915").bytes_le
SAVE, RESTORE = 0x4101, 0x4102
FIELD = 0x4200
STORE = b'O4MFView'
SIZE = 35   # channel, index, 3 * 5 pairs, hysteresis, EMA, critical temperature
VENDOR_PATH = bytes.fromhex("01041400") + DRIVER + bytes.fromhex("7fff0400")
END = b"\x29\x02"
# Use only Chinese glyphs already present in the stock setup language.
ROWS = [
    ("English", "Français", "简体中文"),
    ("Custom Fan Speed", "Vitesse personnalisée", "自定义风扇速度"),
    ("Temperature must increase. Speed must not decrease.",
     "Température croissante et vitesse non décroissante.", "温度应从小到大，速度不能降低。"),
    ("Fan group", "Ventilateurs", "风扇组"),
    ("Temperature level", "Niveau", "温度等级"),
    ("Temperature (C)", "Température (C)", "温度 (C)"),
    ("Fan speed (%)", "Vitesse (%)", "风扇速度 (%)"),
    ("Save and apply", "Enregistrer et appliquer", "保存并应用"),
    ("Restore defaults", "Valeurs par défaut", "恢复默认"),
    ("Apply now and on startup.", "Appliquer maintenant et au démarrage.", "保存后生效，开机时自动应用。"),
    ("Return control to Lenovo.", "Rétablir la gestion Lenovo.", "清除自定义设置，恢复联想智能散热。"),
    ("Cooling hysteresis (C)", "Hystérésis (C)", "降温滞后 (C)"),
    ("Response", "Réponse", "响应速度"),
    ("Thermal protection (C)", "Protection thermique (C)", "高温保护 (C)"),
    ("FAN1  CPU", "FAN1  CPU", "FAN1  CPU"),
    ("FAN2  Rear", "FAN2  Arrière", "FAN2  后置"),
    ("FAN3  Top + front", "FAN3  Haut + avant", "FAN3  上部和前置"),
    *[(f"P{i}",)*3 for i in range(1, 6)],
    ("0  Off", "0  Sans filtre", "0  关闭"),
    ("1  Fast", "1  Rapide", "1  快"),
    ("2  Medium", "2  Moyenne", "2  中"),
    ("3  Slow", "3  Lente", "3  慢"),
    ("4  Very slow", "4  Très lente", "4  最慢"),
    ("Fan speed", "Vitesse", "风扇速度"),    # 28, live summary
    ("Lenovo",)*3,                          # 29, live status
    ("Select the fans to adjust.", "Sélectionner les ventilateurs.", "选择要调整的风扇。"),
    ("Select a point, then set temperature and speed.",
     "Choisir un point puis régler la température et la vitesse.", "选择温度等级，调整温度和速度。"),
    ("Delay speed reduction as the temperature falls.", "Retarder le ralentissement.", "温度降低时，延后降低速度。"),
    ("A slower response reduces speed changes.", "Réduire les changements de vitesse.", "响应越慢，速度变化越小。"),
    ("The lower EC limit takes priority.", "La limite EC reste prioritaire.", "温度上限使用 EC 和此设置中的较小值。"),
]
STRINGS = dict(zip(("en-US", "fr-FR", "zh-chs"), zip(*ROWS)))


def string(text):
    return b"\x14" + (text + "\0").encode("utf-16le")


def package(kind, data):
    return pack("<I", len(data) + 4 | (kind << 24)) + data


def setup_link(token, help_token=None):
    return pack("<BBHHHHHBHH", 15, 33, token, help_token or token, LINK_ID, 0, 0xffff, 0, 1, 0) + FORMSET


def question(op, label, help_id, qid, offset=0xffff, tail=b''):
    return pack("<BBHHHHHB", op, 0x80 | (13+len(tail)), label, help_id, qid,
                int(offset != 0xffff), offset, 4) + tail


def numeric(label, offset, low, high, help_id=3):
    return question(7, label, help_id, FIELD+offset, offset, bytes([0x10, low, high, 1])) + END


# No REF3 or second form. The action belongs to Setup's existing cooling form.
POPUP_ACTION = question(12, POPUP_TOKEN, POPUP_TOKEN, LINK_ID, tail=b'\0\0') + END
# The inline action uses a dedicated help token on the original Setup page.
INLINE_ACTION = question(12, POPUP_TOKEN, POPUP_TOKEN+1, SAVE, tail=b'\0\0') + END


def select(label, help_id, offset, first_token, count):
    options = b''.join(pack("<BBHBBB", 9, 7, first_token+i, 0, 0, i) for i in range(count))
    return question(5, label, help_id, FIELD+offset, offset, bytes([0x10, 0, count-1, 0])) + options + END


def show_if(offset, value, contents):
    # SuppressIf NOT (field == value). Scoped expression matches Lenovo Setup.
    return b'\x0a\x82' + pack('<BBHH', 0x12, 0x86, FIELD+offset, value) + b'\x17\x02' + END + contents + END


DRAG_STRINGS = {
    "en-US": ("English", "Custom Fan Speed", "Adjust fan speed", "Drag points to adjust. Save applies now and on startup."),
    "fr-FR": ("Français", "Vitesse personnalisée", "Régler la vitesse", "Déplacer les points puis enregistrer."),
    "zh-chs": ("简体中文", "自定义风扇速度", "调整风扇速度", "保存后立即生效，开机自动应用。恢复默认后由联想智能散热控制。"),
}


LAUNCH_STRINGS = {
    "en-US": ("English", POPUP_LABELS["en-US"], "Open fan curve", "Press Enter to adjust the fan curve."),
    "fr-FR": ("Français", POPUP_LABELS["fr-FR"], "Ouvrir la courbe", "Appuyez sur Entrée pour régler la courbe."),
    "zh-chs": ("简体中文", POPUP_LABELS["zh-chs"], "打开风扇曲线", "按 Enter 调整风扇曲线。"),
}
LAUNCH_LINK = setup_link(POPUP_TOKEN, POPUP_TOKEN+1)

# Keep the stock Setup variable, permissions and mode callbacks entirely
# in the original 0x2875 form. Only the new page owns the curve action.
STOCK_COOLING = bytes.fromhex("0f0f8f0790078d010000ffff007528")
COOLING_LINK = pack("<BBHHHHHBHH", 15, 33, 0x78f, 0x790, 0x18d, 0, 0xffff, 0, 1, 0) + FORMSET
MODE_LINK = pack("<BBHHHHHBHH", 15, 33, 5, 6, LINK_ID, 0, 0xffff, 0, 0x2875, 0) + OEM_FORMSET
COOLING_STRINGS = {
    "en-US": ("English", "Intelligent Cooling", POPUP_LABELS["en-US"], "Adjust fan speed by temperature.",
              "Performance Mode", "Performance / Balance / Quiet"),
    "fr-FR": ("Français", "Refroidissement intelligent", POPUP_LABELS["fr-FR"],
              "Régler la vitesse selon la température.", "Mode de performance", "Performance / Équilibré / Silencieux"),
    "zh-chs": ("简体中文", "智能散热", POPUP_LABELS["zh-chs"], "按温度调整风扇速度。",
               "性能模式", "性能模式 / 均衡模式 / 静音模式"),
}


def drag_packages(strings=DRAG_STRINGS, before_action=b""):
    # The callback dispatches the editor action by its SAVE question ID.
    formset = b"\x0e\xa7" + FORMSET + pack("<HHB", 2, 4, 1) + SETUP_CLASS
    form = pack("<BBHH", 1, 0x86, 1, 2) + before_action + question(12, 3, 4, SAVE, tail=b"\0\0")
    data = package(2, formset + form + END * 3)
    for lang, rows in strings.items():
        code = lang.encode() + b"\0"
        size = 46 + len(code)
        data += package(4, pack("<II32xH", size, size, 1) + code + b"".join(map(string, rows)) + b"\0")
    data += package(0xdf, b"")
    return DRIVER + pack("<I", 20 + len(data)) + data


def launch_packages():
    return drag_packages(LAUNCH_STRINGS)


def cooling_packages():
    return drag_packages(COOLING_STRINGS, MODE_LINK)


def form_packages(preview=False):
    formset = b"\x0e\xa7" + FORMSET + pack("<HHB", 2, 3, 1) + SETUP_CLASS
    varstore = bytes([0x24, 23+len(STORE)]) + FORMSET + pack("<HH", 1, SIZE) + STORE + b'\0'
    form = pack("<BBHH", 1, 0x86, 1, 2)
    # EFI_IFR_TEXT with a nested EFI_IFR_IMAGE. All input stays in the browser.
    form += pack('<BBHHHBBH', 3, 0x88, 28, 3, 29, 4, 4, 1) + END
    form += select(4, 30, 0, 15, 3) + select(5, 31, 1, 18, 5)
    for channel in range(3):
        pairs = b''
        for index in range(5):
            off = 2 + 10*channel + 2*index
            pairs += show_if(1, index, numeric(6, off, 20, 100) + numeric(7, off+1, 0, 100))
        form += show_if(0, channel, pairs)
    form += question(12, 8, 10, SAVE, tail=b'\0\0') + END
    form += question(12, 9, 11, RESTORE, tail=b'\0\0') + END
    form += numeric(12, 32, 0, 15, 32) + select(13, 33, 33, 23, 5) + numeric(14, 34, 60, 105, 34)
    data = package(2, formset + varstore + form + END * 2)
    for lang, strings in STRINGS.items():
        if preview:
            strings = list(strings)
            strings[1] += "  [TEST]"
            strings[7] += "  [TEST]"
            strings[8] += "  [TEST]"
            strings[9] = strings[10] = {"en-US": "RAM only. No EC or NVRAM changes.",
                "fr-FR": "Test en mémoire uniquement.", "zh-chs": "仅测试，不更改 EC 和 NVRAM 设置。"}[lang]
        language = lang.encode("ascii") + b"\0"
        size = 46 + len(language)
        header = pack("<II32xH", size, size, 1) + language
        data += package(4, header + b"".join(map(string, strings)) + b"\0")
    # Image 1 is replaced by the driver through HII SetImage. White 1x1 fallback.
    data += package(6, pack("<IIBHH", 12, 0, 0x16, 1, 1) + b'\xff\xff\xff\0')
    data += package(0xdf, b"")
    return DRIVER + pack("<I", 20 + len(data)) + data


def write_header(name, preview):
    hdr = "GUID=" + FORMSET.hex() + "&NAME=" + STORE.decode().encode("utf-16be").hex() + "&PATH=" + VENDOR_PATH.hex()
    with (BUILD / name).open("w", encoding="ascii") as out:
        guid = UUID(bytes_le=FORMSET)
        ids = ','.join(str(n) for n in FORMSET[8:])
        print(f"#define VIEW_GUID {{{guid.time_low},{guid.time_mid},{guid.time_hi_version},{{{ids}}}}}", file=out)
        for name in ("SAVE", "RESTORE", "FIELD", "SIZE"):
            print(f"#define VIEW_{name} {globals()[name]}", file=out)
        print(f'#define VIEW_HEADER L"{hdr}"', file=out)
        print(f'#define VIEW_FIELDS L"&OFFSET=0000&WIDTH={SIZE:04x}"', file=out)
        print(f'#define VIEW_NAME L"{STORE.decode()}"', file=out)
        for name, data in (("vendor_path", VENDOR_PATH), ("packages", form_packages(preview))):
            print(f"static UINT8 {name}[] = {{{','.join(map(str, data))}}};", file=out)

if __name__ == "__main__":
    BUILD.mkdir(exist_ok=True)
    write_header("o4mf_hii.h", False)
    for name, action in (("o4mf_popup.h", POPUP_ACTION), ("o4mf_inline.h", INLINE_ACTION)):
        with (BUILD / name).open("w", encoding="ascii") as out:
            print(f"#define POPUP_ID {int.from_bytes(action[6:8], 'little')}", file=out)
            for key, buf in (("setup_formset", OEM_FORMSET), ("popup_action", action)):
                print(f"static const UINT8 {key}[] = {{{','.join(map(str, buf))}}};", file=out)
    for name, pkg in (("o4mf_drag.h", drag_packages()), ("o4mf_launch.h", launch_packages()),
                      ("o4mf_cooling.h", cooling_packages())):
        with (BUILD / name).open("w", encoding="ascii") as out:
            print(f"#define DRAG_ACTION {SAVE}", file=out)
            for key, buf in (("vendor_path", VENDOR_PATH), ("packages", pkg)):
                print(f"static UINT8 {key}[] = {{{','.join(map(str, buf))}}};", file=out)
    # Separate handles and IDs isolate the preview from installed forms.
    FORMSET = UUID("46227bd2-1198-456a-ad88-25528041dc6e").bytes_le
    DRIVER = UUID("31d7a398-6468-40a2-9076-a23659c508a3").bytes_le
    VENDOR_PATH = bytes.fromhex("01041400") + DRIVER + bytes.fromhex("7fff0400")
    write_header("o4mf_preview.h", True)
