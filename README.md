# CAssembly NoContent

CAssembly — отдельная версия NoContent. У CAssembly свои файлы settings.ca и session-1.ca … session-3.ca.

## Как запустить

- **Windows.** Распакуйте архив целиком и запустите CAssembly.exe из папки сборки. Меню управляется цифрами. Команда `CAssembly.exe --play --mod mods/first-room.wasm` открывает игру с указанным модом.
- **Linux.** Распакуйте архив и из его папки запустите `./CAssembly`. Для интерактивной игры текущая Linux-сборка использует системный framebuffer.
- **Web.** Поместите содержимое Web-архива на статический HTTP/HTTPS-сервер и откройте index.html. Кнопка **Load mod (.wasm)** загружает собранный мод.
- **Android.** Установите APK и откройте окно **Моды**.

**First Room** — стандартная бетонная комната из оригинальной NoContent. В новой сессии стоят три куба. На ПК их можно толкнуть клавишей F, на Android — кнопкой «Толкнуть». Демонстрационные ящики можно загрузить отдельно из first-room.wasm.

## Сборка игры

Для сборки нужны Python 3 и Zig 0.15.2. Zig можно указать через переменную окружения ZIG для Windows и Linux. Для запуска готовой игры эти инструменты не требуются.

- Windows — `build.cmd` с Visual Studio C++ Build Tools, x86 и Windows SDK.
- Linux — `sh build-linux.sh` с системным C-компилятором. При кросс-компиляции задайте CC и передайте `--x86` или `--x64` для целевой x86-разрядности.
- Web — `pwsh -File build-web.ps1 -Zig zig`.
- Android — `python build-android.py --sdk ПУТЬ --jdk ПУТЬ --zig zig`. Упаковщик использует Android API 35 и Android Build Tools в Windows.

SDK поставляется отдельно. Контракт модов, сборка шаблона и примеры описаны в [sdk/README.md](sdk/README.md).
