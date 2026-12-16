# Sourced by the packaging scripts (build-mac.sh, build-windows.sh, build-linux.sh, linux/docker-build.sh).
# One identity per release, the SAME on macOS, Windows and Linux, because network games are played only between
# exactly the same build (src/net_join.h):
#   UA_BUILD_ID       the source commit: the first 12 characters of its full id (git rev-parse HEAD), taken from the
#                     checkout when not set; set it explicitly where there is no checkout (e.g. inside a container)
#   UA_RELEASE_LABEL  shown after the version for a test release ("beta 2"); empty for a final release
# Every platform's package of one release must be built with the same two values. Anything else stops the build.
# Needs ROOT (the repository root).
if [ -z "${UA_BUILD_ID:-}" ]; then
    # a fixed 12-character prefix of the full commit id (an abbreviation could grow with the repository)
    UA_BUILD_ID="$(git -C "$ROOT" rev-parse HEAD 2>/dev/null | cut -c1-12)" || UA_BUILD_ID=""
fi
case "$UA_BUILD_ID" in
    gate|dev-*) ;;   # test builds: never compatible with a release (their ids differ from any commit id)
    *) printf '%s\n' "$UA_BUILD_ID" | grep -Eq '^[0-9a-f]{12}$' \
        || { echo "release identity: UA_BUILD_ID must be the 12-hex source commit (got '${UA_BUILD_ID}')" >&2; exit 1; } ;;
esac
UA_RELEASE_LABEL="${UA_RELEASE_LABEL:-}"
printf '%s\n' "$UA_RELEASE_LABEL" | grep -Eq '^[A-Za-z0-9 .+-]{0,24}$' \
    || { echo "release identity: UA_RELEASE_LABEL may hold letters, digits, space . + - (24 at most)" >&2; exit 1; }
export UA_BUILD_ID UA_RELEASE_LABEL
echo "release identity: build $UA_BUILD_ID${UA_RELEASE_LABEL:+, label '$UA_RELEASE_LABEL'}"
