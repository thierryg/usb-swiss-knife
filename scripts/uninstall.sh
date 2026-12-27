#!/usr/bin/env bash
# Undoes the actions of install.sh, which are recorded in a journal: files, packages,
# repositories and USE flags. The settings and the history of the user are also deleted.
set -Eeuo pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=scripts/lib/common.sh
source "$SCRIPT_DIR/lib/common.sh"

usage() {
    cat <<'TEXT'
Usage: uninstall.sh [options]

Options:
  --keep-data       Keep the settings and the history of the devices
  --keep-packages   Keep the packages added by the installation
  --yes             Do not ask for a confirmation
  --dry-run         Show the commands without running them
  --help            Show this help
TEXT
}

KEEP_PACKAGES=0
KEEP_DATA=0

parse_arguments() {
    while (($#)); do
        case "$1" in
            --keep-data) KEEP_DATA=1 ;;
            --keep-packages) KEEP_PACKAGES=1 ;;
            --yes | -y) ASSUME_YES=1 ;;
            --dry-run) DRY_RUN=1 ;;
            --help | -h)
                usage
                exit 0 ;;
            *) die "Unknown option: $1 (see --help)" ;;
        esac
        shift
    done
}

# is_safe_path PATH PREFIX: the journal must not lead outside of the prefix. The two other
# files are in directories that polkit and Portage impose.
is_safe_path() {
    [[ "$1" != *"/../"* && "$1" != *"/.." ]] || return 1
    case "$1" in
        "$2"/* | \
            /etc/portage/package.use/usb-swiss-knife | \
            /usr/share/polkit-1/actions/io.github.thierryg.usbswissknife.policy) return 0 ;;
        *) return 1 ;;
    esac
}

stop_program() {
    local prefix="$1" pid
    while IFS= read -r pid; do
        # Only this installation is concerned, not a development build.
        if [[ "$(readlink "/proc/$pid/exe" 2>/dev/null)" == "$prefix/bin/usb-swiss-knife"* ]]; then
            info "Stopping USB Swiss Knife"
            run kill "$pid" || true
        fi
    done < <(pgrep -u "$(id -u)" -f "^$prefix/bin/usb-swiss-knife" 2>/dev/null || true)
}

remove_files() {
    local prefix="$1" file directory
    info "Removing the files"
    while IFS= read -r file; do
        if ! is_safe_path "$file" "$prefix"; then
            warn "Ignoring an unexpected path: $file"
            continue
        fi
        [[ -e "$file" || -L "$file" ]] && run "${SUDO[@]}" rm -f -- "$file"
        # Only the directories named after the application are ours.
        directory="$(dirname -- "$file")"
        while [[ "$directory" == *"/usb-swiss-knife"* ]]; do
            run "${SUDO[@]}" rmdir -- "$directory" 2>/dev/null || break
            directory="$(dirname -- "$directory")"
        done
    done < <(recorded file)
    if [[ -d "$prefix/share/icons/hicolor" ]]; then
        run "${SUDO[@]}" touch "$prefix/share/icons/hicolor" || true
    fi
    if ! compgen -G "$prefix/share/applications/*.desktop" >/dev/null; then
        # The cache was created by the installation and nothing uses it anymore.
        run "${SUDO[@]}" rm -f -- "$prefix/share/applications/mimeinfo.cache"
    elif command -v update-desktop-database >/dev/null; then
        run "${SUDO[@]}" update-desktop-database -q "$prefix/share/applications" 2>/dev/null || true
    fi
}

remove_recorded_packages() {
    local -a packages=() installed=()
    local package
    mapfile -t packages < <(recorded package)
    ((${#packages[@]})) || return 0
    if [[ "$KEEP_PACKAGES" == 1 ]]; then
        info "Keeping the ${#packages[@]} packages added by the installation"
        return 0
    fi
    mapfile -t installed < <(LC_ALL=C comm -12 <(printf '%s\n' "${packages[@]}" | LC_ALL=C sort -u) \
        <(list_installed_packages))
    ((${#installed[@]})) || return 0
    info "Packages added by the installation:"
    for package in "${installed[@]}"; do
        detail "$package"
    done
    if ask "Remove these ${#installed[@]} packages?" y; then
        remove_packages "${installed[@]}" ||
            warn "The packages were kept, because other software uses them."
    fi
}

disable_repositories() {
    local repository
    while IFS= read -r repository; do
        info "Disabling the $repository repository"
        as_root dnf config-manager --set-disabled "$repository" || true
    done < <(recorded repository)
}

remove_preferences() {
    [[ "$KEEP_DATA" == 0 ]] || return 0
    info "Deleting the settings and the history of the devices"
    run rm -rf -- "${XDG_CONFIG_HOME:-$HOME/.config}/$APP_ID" "${XDG_DATA_HOME:-$HOME/.local/share}/$APP_ID" \
        "${XDG_CACHE_HOME:-$HOME/.cache}/$APP_ID"
}

main() {
    parse_arguments "$@"
    detect_distribution
    setup_privileges
    set_journal
    [[ -r "$JOURNAL" ]] || die "No installation was found (missing journal: $JOURNAL)."
    local prefix
    prefix="$(recorded prefix | tail -n 1)"
    if [[ -n "$prefix" ]]; then
        info "Removing USB Swiss Knife from $prefix"
    else
        info "Undoing an incomplete installation"
        prefix=/nonexistent
    fi
    ask "Continue?" y || die "Cancelled."

    stop_program "$prefix"
    remove_recorded_packages
    disable_repositories
    remove_files "$prefix"
    remove_preferences
    run "${SUDO[@]}" rm -f -- "$JOURNAL"
    run "${SUDO[@]}" rmdir -- "$STATE_DIR" 2>/dev/null || true
    info "USB Swiss Knife was removed."
}

main "$@"
exit 0
