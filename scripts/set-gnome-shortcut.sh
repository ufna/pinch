#!/usr/bin/env bash
# Переназначает существующий ярлык GNOME custom0 (сейчас Shift+Super+S → gnome-screenshot -a)
# на pinch, предварительно разрешив ему снимки через портал (allow-gnome-screenshots.sh рядом).
# Запускает только пользователь. Печатает прежние значения для отката.
set -euo pipefail

BIN="${1:-$HOME/.local/bin/pinch}"
if [[ ! -x "$BIN" ]]; then
    echo "Не найден исполняемый файл: $BIN" >&2
    exit 1
fi
BIN="$(realpath "$BIN")"
if [[ "$BIN" == *"'"* ]]; then
    echo "Путь не должен содержать апостроф: $BIN" >&2
    exit 1
fi

if [[ "$BIN" =~ [[:space:]\\\"] ]]; then
    echo "Путь не должен содержать пробелы, обратный слэш и двойную кавычку (GNOME разбирает команду как shell): $BIN" >&2
    exit 1
fi

LIST_SCHEMA=org.gnome.settings-daemon.plugins.media-keys
SCHEMA=org.gnome.settings-daemon.plugins.media-keys.custom-keybinding
KPATH=/org/gnome/settings-daemon/plugins/media-keys/custom-keybindings/custom0/

if ! gsettings get "$LIST_SCHEMA" custom-keybindings | grep -qF "$KPATH"; then
    echo "Ярлык custom0 не найден в custom-keybindings — создайте ярлык в настройках GNOME вручную." >&2
    exit 1
fi

# Без заранее выданного разрешения портал GNOME откажет в снимке (см. allow-gnome-screenshots.sh).
# Сначала разрешение: если хранилище недоступно, ярлык остаётся прежним. Путь — отдельными присваиваниями,
# чтобы set -e остановил скрипт, а не запустил ./allow-gnome-screenshots.sh из текущего каталога.
self="$(realpath "${BASH_SOURCE[0]}")"
dir="$(dirname "$self")"
if [[ "$(basename "$BIN")" != pinch ]]; then
    echo "Внимание: портал берёт идентификатор приложения из имени исполняемого файла ($(basename "$BIN")), а разрешение выдаётся только для pinch и io.github.ufna.pinch." >&2
fi
bash "$dir/allow-gnome-screenshots.sh"

echo "Прежние значения ярлыка (для отката через gsettings set):"
for key in name command binding; do
    printf '  %s = %s\n' "$key" "$(gsettings get "$SCHEMA:$KPATH" "$key")"
done

gsettings set "$SCHEMA:$KPATH" name "'pinch'"
gsettings set "$SCHEMA:$KPATH" command "'$BIN'"
echo "Готово: $(gsettings get "$SCHEMA:$KPATH" binding) → $BIN"
