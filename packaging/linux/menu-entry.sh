# UA Reforged (Linux) - the application menu entry (launcher.sh --add-to-menu / --remove-from-menu).
# The entry also opens join links (uareforged://join/<code>, from the site's join page): MimeType
# x-scheme-handler/uareforged, and Exec= hands the link over as the one argument after -joinlink (%u is one argument
# by the desktop entry rules, never read by a shell; the game checks it again, src/join_link.h).
# Sourced by launcher.sh; tests/packaging/desktop_entry_test.py tests the Exec= quoting.

# desktop_exec_arg <text>: one argument for an Exec= line, quoted by the desktop entry rules: inside double quotes,
# '"', '`', '$' and '\' get a backslash; '%' is written '%%'; then the file's own escaping doubles every backslash.
desktop_exec_arg() {
    local s="$1"
    s="${s//\\/\\\\}"; s="${s//\"/\\\"}"; s="${s//\`/\\\`}"; s="${s//\$/\\\$}"
    s="${s//%/%%}"
    s="${s//\\/\\\\}"
    printf '"%s"' "$s"
}

# menu_entry_write <program> <the package's .desktop file> <output file>: the entry for this AppImage or folder
menu_entry_write() {
    local target="$1" src="$2" out="$3" line
    case "$target" in *$'\n'*|*$'\r'*) return 1 ;; esac
    {
        while IFS= read -r line || [ -n "$line" ]; do
            case "$line" in
                Exec=*) printf 'Exec=%s -joinlink %%u\n' "$(desktop_exec_arg "$target")" ;;
                *) printf '%s\n' "$line" ;;
            esac
        done < "$src"
    } > "$out.tmp" && mv -f "$out.tmp" "$out"
}

# menu_add <program> <package folder> <data home>: the menu entry, its icon and the join link handler
menu_add() {
    local target="$1" here="$2" data="$3"
    mkdir -p "$data/applications" "$data/icons/hicolor/256x256/apps" || return 1
    cp "$here/ua-reforged.png" "$data/icons/hicolor/256x256/apps/ua-reforged.png" || return 1
    menu_entry_write "$target" "$here/ua-reforged.desktop" "$data/applications/ua-reforged.desktop" || return 1
    # the desktop's list of which program opens which link (not every desktop needs it; quiet when missing)
    command -v update-desktop-database >/dev/null 2>&1 && update-desktop-database "$data/applications" >/dev/null 2>&1
    command -v xdg-mime >/dev/null 2>&1 && xdg-mime default ua-reforged.desktop x-scheme-handler/uareforged >/dev/null 2>&1
    return 0
}

# menu_remove <data home>: the entry and its icon (join links then open nothing); a default handler line the desktop
# keeps in mimeapps.list points at the removed entry and is ignored
menu_remove() {
    local data="$1"
    rm -f "$data/applications/ua-reforged.desktop" "$data/icons/hicolor/256x256/apps/ua-reforged.png"
    command -v update-desktop-database >/dev/null 2>&1 && update-desktop-database "$data/applications" >/dev/null 2>&1
    return 0
}
