#!/bin/sh
# sys.audio, sys.mic, sys.midi (module sound): a plugin's C runs only for the real ones, `hua trust` names them, and the audit refuses a
# call that plays, records or uses MIDI without the word in `needs`. Run alone: sh compiler/tests/sound_caps/run.sh. Windows twin: run.ps1.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
D=compiler/tests/sound_caps; T=$(mktemp -d "${TMPDIR:-/tmp}/sound_caps.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0; n=0
bad() { echo "FAIL sound_caps: $1"; fail=1; }
export HUA_PLUGIN_ROOT="$ROOT/$D/shipped"
sh hua.sh build $D/entry.hua -o "$T/entry" >"$T/o" 2>&1 || { echo "FAIL sound_caps: entry.hua does not build: $(tail -5 "$T/o")"; exit 1; }
n=$((n+1)); "$T/entry" >"$T/o" 2>&1; [ "$(cat "$T/o")" = "[11, 22, 34]" ] || bad "the real ones: $(cat "$T/o")"
n=$((n+1)); "$T/entry" fake >"$T/o" 2>&1 && bad "a fake reached a native rule that cannot fail"
grep -Fq "fault[R821]" "$T/o" && grep -Fq "needs the real sound output; use its fake" "$T/o" || bad "a fake for a native rule that cannot fail: $(cat "$T/o")"
mkdir -p "$T/plugins"; n=$((n+1)); HUA_PLUGIN_ROOT="$T/plugins" sh hua.sh trust $D/plugins/snddemo >"$T/o" 2>&1
for w in "play sound (\`audio\` in its needs)" "use the microphone (\`mic\` in its needs)" "use the MIDI ports (\`midi\` in its needs)"; do grep -Fq "asks to $w" "$T/o" || bad "hua trust does not say \"$w\": $(cat "$T/o")"; done
# audit <what the C does> <needs> <ok, or the name that must be refused>
audit() {
  n=$((n+1)); rm -rf "$T/try"; mkdir -p "$T/try/native"
  if [ -f "$4" ]; then cp "$4" "$T/try/native/try.c"; else cp $D/try.c "$T/try/native/try.c"; fi
  printf '{\n  "needs": [%s],\n  "native": {"abi":2,"sources":["native/try.c"],"include":[],"defines":["%s"],"audit":"native/AUDIT.txt"}\n}\n' "$2" "$1" >"$T/try/plugin.json"
  sh tools/plugin_audit.sh "$T/try" --write >"$T/o" 2>&1; rc=$?
  if [ "$3" = ok ]; then [ $rc -eq 0 ] || bad "the audit refuses $1 with needs $2: $(cat "$T/o")"
  else [ $rc -eq 1 ] && grep -q "but its C code calls: .*$3" "$T/o" || bad "the audit lets $1 pass with needs [$2] (status $rc): $(cat "$T/o")"; fi
}
if [ "$(uname)" = Linux ] && command -v nm >/dev/null 2>&1; then
  audit PLAY '"audio"' ok; audit RECORD '"mic"' ok; audit MIDI '"midi"' ok
  audit PLAY '"mic", "midi"' waveOutGetNumDevs; audit RECORD '"audio", "midi"' waveInGetNumDevs; audit MIDI '"audio", "mic"' midiInGetNumDevs
  # a name given to dlsym, and the direction given to a call that does both
  printf '#include <dlfcn.h>\nint hp_try_go(void* c) { return dlsym(dlopen("libasound.so.2", RTLD_NOW), "snd_pcm_readi") != 0; }\n' >"$T/byname.c"
  audit X '"audio"' 'snd_pcm_readi(mic)' "$T/byname.c"; audit X '"mic"' ok "$T/byname.c"
  printf 'int snd_pcm_open(void**, const char*, int, int);\nenum { SND_PCM_STREAM_PLAYBACK, SND_PCM_STREAM_CAPTURE };\nint hp_try_go(void* c) { return snd_pcm_open(&c, "default", SND_PCM_STREAM_CAPTURE, 0); }\n' >"$T/dir.c"
  audit X '"audio"' 'SND_PCM_STREAM_CAPTURE(mic)' "$T/dir.c"; audit X '"audio", "mic"' ok "$T/dir.c"
  n=$((n+1)); sh tools/plugin_audit.sh $D/plugins/snddemo --check >"$T/o" 2>&1 || bad "the audit of snddemo: $(cat "$T/o")"
else echo "SKIP sound_caps: the audit part (Linux with nm)"; fi
[ $fail -eq 0 ] && echo "PASS sound_caps ($n checks)"
exit $fail
