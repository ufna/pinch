#!/usr/bin/env bash
# Заранее разрешает pinch снимки экрана через портал GNOME (хранилище разрешений, таблица screenshot).
# Зачем: GNOME показывает запрос разрешения только сфокусированному приложению, а у pinch
# в момент снимка ещё нет окна — запрос отклоняется, и снимок не делается.
# Идентификатор приложения портал 1.18 берёт из systemd-scope процесса: `pinch` при запуске
# ярлыком, `io.github.ufna.pinch` при запуске из .desktop; портал ≥ 1.19 — из Registry
# (`io.github.ufna.pinch`). Поэтому разрешаем оба. Запускает только пользователь.
# Печатает прежнее состояние и команды для отката (до изменений).
set -euo pipefail

DEST=org.freedesktop.impl.portal.PermissionStore
OBJ=/org/freedesktop/impl/portal/PermissionStore
IFACE=org.freedesktop.impl.portal.PermissionStore
TABLE=screenshot
ID=screenshot
APPS=(pinch io.github.ufna.pinch)
NOT_FOUND=org.freedesktop.portal.Error.NotFound

err="$(mktemp)"
trap 'rm -f "$err"' EXIT

# Вызов хранилища: stdout — ответ, stderr — в $err (не смешивается с ответом).
store() {
    gdbus call --session --dest "$DEST" --object-path "$OBJ" --method "$IFACE.$1" "${@:2}" 2>"$err"
}

# Ошибка «нет записи» — ожидаемая; любая другая — выход.
expect_not_found() {
    if ! grep -qF "$NOT_FOUND" "$err"; then
        echo "Ошибка хранилища разрешений: $(cat "$err")" >&2
        exit 1
    fi
}

# Аргумент команды для копирования в shell.
shq() {
    if [[ -z "$1" ]]; then
        printf "''"
    elif [[ "$1" =~ ^[A-Za-z0-9_.@/-]+$ ]]; then
        printf '%s' "$1"
    elif [[ "$1" != *[\"\$\`\\\!]* ]]; then
        printf '"%s"' "$1"
    else
        printf '%q' "$1"
    fi
}

# Печатает команду gdbus для метода хранилища с аргументами.
cmd() {
    local line="gdbus call --session --dest $DEST --object-path $OBJ --method $IFACE.$1" arg
    for arg in "${@:2}"; do
        line+=" $(shq "$arg")"
    done
    printf '  %s\n' "$line"
}

echo "Прежнее состояние ($TABLE/$ID):"
have_entry=1
if prev="$(store Lookup "$TABLE" "$ID")"; then
    printf '  %s\n' "$prev"
else
    expect_not_found
    have_entry=0
    echo "  записи не было"
fi

# Прежние разрешения приложения в записи GVariant (например, ['no']); пусто — разрешений не было.
old_perms() {
    local out
    [[ "$have_entry" == 1 ]] || return 0
    if out="$(store GetPermission "$TABLE" "$ID" "$1")"; then
        out="${out#(}"
        out="${out%,)}"
        [[ "$out" == "@as []" || "$out" == "[]" ]] || printf '%s' "$out"
    else
        expect_not_found
    fi
}

# Пустой идентификатор — процессы без app-scope; 'yes' для него разрешает снимки им всем без вопросов.
# Присваивание отдельно: так set -e остановит скрипт при ошибке внутри $(...).
unscoped="$(old_perms '')"
if [[ "$unscoped" == *"'yes'"* ]]; then
    {
        echo "Внимание: снимки разрешены пустому идентификатору (''), то есть всем процессам вне песочницы без"
        echo "app-scope. Скорее всего, это согласие в общем диалоге GNOME. Отозвать (скрипт этого не делает):"
        cmd DeletePermission "$TABLE" "$ID" ''
    } >&2
fi

declare -A old=()
for app in "${APPS[@]}"; do
    old[$app]="$(old_perms "$app")"
done

echo "Откат:"
for app in "${APPS[@]}"; do
    if [[ -z "${old[$app]}" ]]; then
        cmd DeletePermission "$TABLE" "$ID" "$app"
    else
        cmd SetPermission "$TABLE" true "$ID" "$app" "${old[$app]}"
    fi
done

for app in "${APPS[@]}"; do
    store SetPermission "$TABLE" true "$ID" "$app" "['yes']" >/dev/null || {
        echo "Не удалось разрешить $app: $(cat "$err")" >&2
        exit 1
    }
    echo "Разрешено: $app"
done
