from argparse import ArgumentParser
from base64 import b64encode
from pathlib import Path
import os
import shutil
import subprocess
from zipfile import ZipFile, ZIP_DEFLATED

ROOT = Path(__file__).resolve().parent


def run(*args):
    subprocess.run(list(map(str, args)), cwd=ROOT, check=True)


def text(path):
    return path.read_text(encoding="utf-8-sig")


def make_page():
    web = ROOT / "build/android/web"
    android = ROOT / "android"
    page = text(web / "index.html").replace('<html lang="en">', '<html lang="ru">')
    page = page.replace("</style>", text(android / "touch.css") + text(android / "menu.css") + "\n</style>")
    page = page.replace('<option value="4">1920×1080 (1080p)</option>', '')
    play = '<button id="play" disabled>Play</button>'
    page = page.replace(play, "").replace('<select id="quality">', '<select id="quality"><option value="-1" selected>240×135</option>')
    page = page.replace('<output id="fps" aria-label="Frames per second"></output>', "")
    page = page.replace("Render world on GPU</label>", "Рендер мира на GPU</label>")
    page = page.replace("Compatible GPU renderer</label>", "Совместимый рендер GPU</label>")
    page = page.replace('<script src="./gpu.js" defer></script>', '')
    for en, ru in (("Resolution", "Разрешение"), ("Indirect light", "Непрямой свет"),
                   ("Mirror", "Отражения"), ("Third person", "Вид от третьего лица"),
                   ("Load mod (.wasm)", "Открыть мод .wasm"),
                   ("Upscaling", "Апскейлинг"), ("Internal scale", "Масштаб рендера"),
                   ("Sharpness", "Резкость"), ("Target FPS", "Целевой FPS"),
                   ("CPU texture streaming", "Стриминг текстур CPU")):
        page = page.replace(en, ru)
    touch_controls = """
<div class="mobile-top">
  <output id="fps" aria-label="FPS"></output>
  <button id="mobile-settings" aria-controls="launcher">Меню</button>
""" + play + """
</div>
<div id="move-stick" class="stick" aria-label="Движение"><span></span></div>
<div id="look-stick" class="stick" aria-label="Камера"><span></span></div>
<div class="touch-actions">
  <button class="touch-action" id="touch-sprint" aria-pressed="false">Спринт</button>
  <button class="touch-action" id="touch-jump">Прыжок</button>
  <button class="touch-action" id="touch-crouch" aria-pressed="false">Присед</button>
  <button class="touch-action" id="touch-push">Толкнуть</button>
</div>
"""
    inline = []
    for filename, element in (("game.wasm", "embedded-wasm"), ("first-room.wasm", "embedded-mod")):
        data = b64encode((web / filename).read_bytes()).decode("ascii")
        inline.append(f'<script id="{element}" type="application/octet-stream">{data}</script>')
    for filename in ("game.js",):
        inline.append("<script>\n" + text(web / filename) + "\n</script>")
    inline.append('<script id="gpu-fragment" type="text/plain">' + text(android / "gpu.frag") + '</script>')
    inline.append('<script id="gpu-resolve" type="text/plain">' + text(android / "gpu_resolve.frag") + '</script>')
    inline.append("<script>\n" + text(android / "gpu.js") + "\n</script>")
    inline.append("<script>\n" + text(android / "touch.js") + "\n</script>")
    inline.append("<script>\n" + text(android / "menu.js") + "\n</script>")
    return page.replace("</main>", touch_controls + text(android / "menu.html") + "</main>").replace(
        '<script src="./game.js" defer></script>', "\n".join(inline)
    )


def first_path(root, name):
    matches = list(root.rglob(name))
    if not matches:
        raise FileNotFoundError(f"{name} under {root}")
    return sorted(matches)[-1]


def main():
    cli = ArgumentParser()
    cli.add_argument("--sdk", type=Path, default=Path(os.environ.get("ANDROID_SDK_ROOT", ".")))
    cli.add_argument("--jdk", type=Path)
    cli.add_argument("--zig", default="zig")
    cli.add_argument("--output", type=Path, default=ROOT / "dist/CAssembly-Android.apk")
    args = cli.parse_args()
    bin_dir = args.jdk.resolve() / "bin" if args.jdk else None
    jdk = lambda name: bin_dir / (name + ".exe") if bin_dir else shutil.which(name) or name
    sdk = args.sdk.resolve()
    android_jar = next((p for p in sdk.rglob("android.jar") if "android-35" in p.parts), None)
    if android_jar is None:
        raise FileNotFoundError("Android API 35 android.jar")
    aapt = first_path(sdk, "aapt2.exe")
    tools = aapt.parent
    run("pwsh", "-NoProfile", "-File", ROOT / "build-web.ps1", "-Zig", args.zig, "-Android")
    build = ROOT / "build/android"
    for name in ("assets", "classes", "dex"):
        (build / name).mkdir(parents=True, exist_ok=True)
    (build / "assets/index.html").write_text(make_page(), encoding="utf-8")
    shutil.copyfile(ROOT / 'vendor/wamr/LICENSE', build / 'assets/WAMR-LICENSE.txt')
    run(jdk("javac"), "--release", "8", "-classpath", android_jar, "-d",
        build / "classes", ROOT / "android/MainActivity.java")
    classes = sorted((build / "classes").rglob("*.class"))
    run(jdk("java"), "-cp", tools / "lib/d8.jar", "com.android.tools.r8.D8",
        "--release", "--min-api", "26", "--lib", android_jar, "--output", build / "dex", *classes)
    unsigned = build / "unsigned.apk"
    run(aapt, "link", "--manifest", ROOT / "android/AndroidManifest.xml",
        "-I", android_jar, "-A", build / "assets", "-o", unsigned)
    with ZipFile(unsigned, "a", ZIP_DEFLATED) as apk:
        apk.write(build / "dex/classes.dex", "classes.dex")
    aligned = build / "aligned.apk"
    run(tools / "zipalign.exe", "-f", "4", unsigned, aligned)
    key = build / "debug.keystore"
    if not key.is_file():
        run(jdk("keytool"), "-genkeypair", "-keystore", key, "-storepass", "android",
            "-alias", "androiddebugkey", "-keypass", "android", "-keyalg", "RSA",
            "-validity", "10000", "-dname", "CN=CAssembly Local Debug")
    output = args.output.resolve()
    output.parent.mkdir(parents=True, exist_ok=True)
    signer = tools / "lib/apksigner.jar"
    run(jdk("java"), "-jar", signer, "sign", "--ks", key, "--ks-pass", "pass:android",
        "--key-pass", "pass:android", "--out", output, aligned)
    run(jdk("java"), "-jar", signer, "verify", "--verbose", output)
    run(aapt, "dump", "badging", output)
    print(output, output.stat().st_size, "bytes")


if __name__ == "__main__":
    main()
