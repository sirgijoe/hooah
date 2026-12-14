# FM-audio

`use audio` decodes WAV, MP3, FLAC and Ogg Vorbis files to samples and writes WAV (a native plugin: dr_wav, dr_flac, dr_mp3 and stb_vorbis vendored in the plugin; no file, network or clock access). Read a file with `files.read_bytes(path)` and give the `Bytes` to `decode`.

- `audio.Audio(channels Int, rate Int, frames Int, samples Bytes)`: `samples` is 16-bit signed little-endian PCM, interleaved by frame (stereo: L0 lo, L0 hi, R0 lo, R0 hi, L1 ...), so `samples.len == frames * channels * 2`. 8-bit, 24-bit, 32-bit and float WAV are converted to this (24-bit drops its low 8 bits, 8-bit is unsigned in the file and signed here).
- `audio.decode(b)` -> `Audio fails audio.Error` (at most `DEFAULT_MAX_FRAMES` = 20000000 frames, 1 to 8 channels, rate up to 768000); `decode_limit(b, max_frames)` takes your own cap (more frames than that is `TooBig`, checked while decoding so a small file cannot claim a huge result). `format_of(b)` -> `"wav"`, `"mp3"`, `"flac"`, `"ogg"` or `"unknown"` from the first bytes only.
- `audio.Error` is `BadData(why)` (not a valid file of its kind, cut short, or an Audio whose fields disagree), `TooBig(why)` (over the frame limit, or no memory) or `Unsupported(why)` (unknown format, Ogg Opus, FLAC in Ogg, AIFF/W64, a Vorbis floor-0 stream, more than 8 channels, a rate above 768000 (a WAV above 384000 is `BadData`)); `kind(e)` -> `"BadData"` / `"TooBig"` / `"Unsupported"`, `message(e)`. `?` needs `fails audio.Error`. WAV and FLAC that end before the frames their header promises are `BadData` (a WAV whose data chunk is longer than the file included); a cut-off MP3 or Ogg returns the whole frames before the cut, or `BadData` when the headers are cut or nothing decodes. An empty WAV (0 frames) is fine; any other format with no audio is `BadData`.
- `audio.encode_wav(a)` -> `Bytes fails Error` (44 byte header, 16-bit PCM); `audio.make(channels, rate, samples)` and `audio.silence(channels, rate, frames)` -> `Audio fails Error`; `valid(a)` -> `Bool`.
- Helpers (each returns a new `Audio`, `fails Error` with `BadData` when `valid(a)` is false): `to_mono(a)` (average, halves away from zero), `gain(a, factor)` (rounded, clipped to -32768 .. 32767), `resample(a, new_rate)` (linear interpolation, no filter: downsampling can alias; `round(frames * new / old)` frames), `slice(a, start, stop)` (frames `start` up to not including `stop`, both held inside 0 .. frames). `duration(a)` -> `Float` seconds, `sample(a, frame, channel)` -> `Int?` (signed, Absent out of range).
- Vendored: dr_wav 0.14.6, dr_flac 0.13.4, dr_mp3 0.7.4, stb_vorbis 1.22 (public domain / MIT-0); SIMD is off so every machine gives the same samples. MP3 and Vorbis decoders produce samples that differ by a rounding step between decoders; do not compare them bit for bit with another program. Windows and macOS are UNTESTED-WIN / UNTESTED-MAC (the C compiles for them: `compiler/tests/audio_plugin/run.sh`).

```
use audio

rule main(sys) fails Text
    raw = sys.files.read_bytes("song.ogg").or_err("cannot read song.ogg")?
    a = audio.decode(raw).or_err("not a good audio file")?
    mono = audio.to_mono(a).or_err("to_mono failed")?
    out = audio.encode_wav(audio.resample(mono, 16000).or_err("resample failed")?).or_err("encode failed")?
    sys.files.write_bytes("song16k.wav", out).or_err("cannot write")?
    sys.print(f"{a.frames} frames at {a.rate} Hz")
end
```
