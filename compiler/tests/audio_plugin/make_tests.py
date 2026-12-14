# Writes plugins/audio/tests/all.hua. The expected sample values come from OTHER decoders, not from the plugin:
# WAV and FLAC from libsndfile (soundfile), MP3 and Ogg Vorbis from ffmpeg (the plugin matches within 1 step), the helpers from a small
# Python model of what each helper is documented to do. Run:  python3 make_tests.py > plugins/audio/tests/all.hua  (needs soundfile, numpy, ffmpeg)
import base64, io, math, re, subprocess, struct, sys, os
import numpy as np, soundfile as sf

HERE = os.path.dirname(os.path.abspath(__file__))
FIX = open(os.path.join(HERE, '../../../plugins/audio/tests/fixtures.hua')).read()
def fx(name): return base64.b64decode(re.search(name + r' = "([^"]+)"', FIX).group(1))
def sfread(name):
    d, rate = sf.read(io.BytesIO(fx(name)), dtype='int32', always_2d=True)
    return (d >> 16).astype(int).tolist(), rate     # frames x channels, 16-bit, low bits dropped
def ffread(name, ext, ch):
    open('/tmp/_fx.' + ext, 'wb').write(fx(name))
    raw = subprocess.run(['ffmpeg', '-v', 'error', '-i', '/tmp/_fx.' + ext, '-f', 's16le', '-'], capture_output=True).stdout
    v = struct.unpack('<%dh' % (len(raw) // 2), raw)
    return [list(v[i:i + ch]) for i in range(0, len(v), ch)]
def hbytes(b): return 'Bytes([' + ', '.join(str(x) for x in b) + ']).or(Bytes(""))'
def rnd(v): return int(math.floor(v + 0.5)) if v >= 0 else -int(math.floor(-v + 0.5))

out = []
def w(s=''): out.append(s)
def t(expr, exp):
    if exp == 'true': w('>> %s' % expr)
    else: w('>> %s == %s' % (expr, exp))
def rule(name, sig, body=None):
    w('rule %s%s' % (name, sig)); w('    ' + (body or 'x')); w('end'); w()

w('// audio plugin tests: every format decoded from small generated files (tests/fixtures.hua), the errors, the limits, the helpers, and a sweep')
w('// that feeds every prefix and many byte flips of each file to the decoders (the run must finish: a crash would end it).')
w('// Expected samples come from other decoders (libsndfile for WAV and FLAC, ffmpeg for MP3 and Ogg Vorbis), see compiler/tests/audio_plugin/make_tests.py.')
w('// The real-disk, sanitizer and cross-target checks are compiler/tests/audio_plugin/run.sh.  Run: hua test plugins/audio/tests/all.hua')
w('use audio')
w('use fixtures')
w()
w('// "channels rate frames" of a decoded file, or the name of the error')
rule('_info', '(b Bytes) Text', '''when audio.decode(b)
        Pass(a) => f"{a.channels} {a.rate} {a.frames}"
        Fail(e) => audio.kind(e)
    end''')
w('// the error name, or "ok"')
rule('_kind', '(b Bytes) Text', '''when audio.decode(b)
        Pass(a) => "ok"
        Fail(e) => audio.kind(e)
    end''')
rule('_kind_limit', '(b Bytes, n Int) Text', '''when audio.decode_limit(b, n)
        Pass(a) => "ok"
        Fail(e) => audio.kind(e)
    end''')
w('// the decoded Audio (an empty one when decoding fails, which the tests would show)')
rule('_dec', '(b Bytes) audio.Audio', '''when audio.decode(b)
        Pass(a) => a
        Fail(e) => audio.Audio(0, 0, 0, Bytes(""))
    end''')
w('// one sample, 99999 when absent')
rule('_s', '(a audio.Audio, f Int, c Int) Int', 'audio.sample(a, f, c).or(99999)')
w('// within `tol` of the expected sample')
rule('_near', '(a audio.Audio, f Int, c Int, want Int, tol Int) Bool', '(_s(a, f, c) - want).abs <= tol')
w('// the same Audio but built from the Bytes of one file: decode(encode(decode(b))) agrees with decode(b)')
rule('_roundtrip', '(b Bytes) Bool', '''a = _dec(b)
    when audio.encode_wav(a)
        Pass(w) => _dec(w) == a
        Fail(e) => false
    end''')
w('// the first n bytes of b')
rule('_cut', '(b Bytes, n Int) Bytes', 'b[0..n]')
w('// b with the byte at i replaced by v')
rule('_with', '(b Bytes, i Int, v Int) Bytes', 'b[0..i].concat(Bytes([v]).or(Bytes(""))).concat(b[i + 1..b.len])')
w('// how many of the prefixes of b (0 bytes up to all of it) decode, and how many of those give an Audio that is not valid()')
rule('_prefix_passes', '(b Bytes) Int', '''n = 0
    each k from 0..b.len + 1
        when audio.decode_limit(_cut(b, k), 200000)
            Pass(a) => n += 1
            Fail(e) => _ = 0
        end
    end
    n''')
rule('_prefix_invalid', '(b Bytes) Int', '''n = 0
    each k from 0..b.len + 1
        when audio.decode_limit(_cut(b, k), 200000)
            Pass(a) =>
                if not audio.valid(a)
                    n += 1
                end
            Fail(e) => _ = 0
        end
    end
    n''')
w('// `count` pseudo-random single-byte changes (a fixed sequence): how many decode, how many decode to an invalid Audio, how many results in all')
rule('_flip_run', '(b Bytes, count Int) [Int]', '''seed = 12345
    passes = 0
    invalid = 0
    total = 0
    each k from 0..count
        seed = (seed * 1103515245 + 12345) % 2147483648
        i = (seed div 16) % b.len
        seed = (seed * 1103515245 + 12345) % 2147483648
        v = (seed div 16) % 256
        when audio.decode_limit(_with(b, i, v), 200000)
            Pass(a) =>
                passes += 1
                if not audio.valid(a)
                    invalid += 1
                end
            Fail(e) => _ = 0
        end
        total += 1
    end
    [passes, invalid, total]''')

# ---- WAV
wav_names = [('WAV_MONO16', 'wav_mono16'), ('WAV_STEREO16', 'wav_stereo16'), ('WAV_U8', 'wav_u8'), ('WAV_S24', 'wav_s24'), ('WAV_S32', 'wav_s32'), ('WAV_F32', 'wav_f32')]
def u8ref(): 
    import wave
    r = wave.open(io.BytesIO(fx('WAV_U8'))); d = r.readframes(r.getnframes()); return [[(x - 128) << 8] for x in d]
for up, low in wav_names:
    if up == 'WAV_U8': data, rate = u8ref(), 8000
    elif up == 'WAV_F32':
        d, rate = sf.read(io.BytesIO(fx(up)), dtype='float32', always_2d=True); data = np.rint(d * 32768).astype(int).tolist()
    elif up in ('WAV_S32', 'WAV_S24'):
        d, rate = sf.read(io.BytesIO(fx(up)), dtype='int32', always_2d=True); data = (d >> 16).astype(int).tolist()
    else: data, rate = sfread(up)
    ch = len(data[0]); n = len(data)
    w('// %s: %d channel(s), %d Hz, %d frames' % (low, ch, rate, n))
    t('_info(fixtures.%s())' % low, '"%d %d %d"' % (ch, rate, n))
    for f in (0, 1, 2, n // 2, n - 1):
        for c in range(ch):
            t('_s(_dec(fixtures.%s()), %d, %d)' % (low, f, c), data[f][c])
    t('_s(_dec(fixtures.%s()), %d, 0)' % (low, n), 99999)
    t('_roundtrip(fixtures.%s())' % low, 'true')
    t('audio.format_of(fixtures.%s())' % low, '"wav"')
    w('rule _wav_%s() Bool' % low); w('    true'); w('end'); w()
t('_info(fixtures.wav_empty())', '"1 8000 0"')
t('_dec(fixtures.wav_empty()).samples.len', 0)
t('_info(fixtures.wav_8ch())', '"8 8000 4"')
t('_info(fixtures.wav_9ch())', '"Unsupported"')
t('_info(fixtures.wav_rate_huge())', '"BadData"')
t('_info(fixtures.wav_lies_huge())', '"BadData"')
t('_info(fixtures.wav_lies_long())', '"BadData"')
rule('_wav_misc', '() Bool', 'true')

# ---- FLAC
for up, low in [('FLAC_MONO', 'flac_mono'), ('FLAC_STEREO', 'flac_stereo'), ('FLAC_S24', 'flac_s24')]:
    data, rate = sfread(up); ch = len(data[0]); n = len(data)
    w('// %s: %d channel(s), %d Hz, %d frames' % (low, ch, rate, n))
    t('_info(fixtures.%s())' % low, '"%d %d %d"' % (ch, rate, n))
    for f in (0, 1, 2, n // 2, n - 1):
        for c in range(ch):
            t('_s(_dec(fixtures.%s()), %d, %d)' % (low, f, c), data[f][c])
    t('_roundtrip(fixtures.%s())' % low, 'true')
    t('audio.format_of(fixtures.%s())' % low, '"flac"')
    rule('_%s_done' % low, '() Bool', 'true')

# ---- Ogg Vorbis (ffmpeg gives the reference; it may return a different number of frames at the ends, so compare the middle)
for up, low, ch, rate, n in [('OGG_MONO', 'ogg_mono', 1, 8000, 800), ('OGG_STEREO', 'ogg_stereo', 2, 44100, 800)]:
    ref = ffread(up, 'ogg', ch)
    w('// %s: %d channel(s), %d Hz, %d frames; samples within 1 of ffmpeg' % (low, ch, rate, n))
    t('_info(fixtures.%s())' % low, '"%d %d %d"' % (ch, rate, n))
    for f in (50, 100, 200, 300, 500):
        for c in range(ch):
            w('>> _near(_dec(fixtures.%s()), %d, %d, %d, 1)' % (low, f, c, ref[f][c]))
    t('_roundtrip(fixtures.%s())' % low, 'true')
    t('audio.format_of(fixtures.%s())' % low, '"ogg"')
    rule('_%s_done' % low, '() Bool', 'true')

# ---- MP3
for up, low, ch, rate, n in [('MP3_MONO', 'mp3_mono', 1, 22050, 5760), ('MP3_STEREO', 'mp3_stereo', 2, 24000, 2880), ('MP3_ID3', 'mp3_id3', 1, 22050, 5760)]:
    ref = ffread(up if up != 'MP3_ID3' else 'MP3_MONO', 'mp3', ch)
    w('// %s: %d channel(s), %d Hz, %d frames; samples within 1 of ffmpeg' % (low, ch, rate, n))
    t('_info(fixtures.%s())' % low, '"%d %d %d"' % (ch, rate, n))
    for f in (700, 1000, 1500, 2000, 2500):
        for c in range(ch):
            w('>> _near(_dec(fixtures.%s()), %d, %d, %d, 1)' % (low, f, c, ref[f][c]))
    t('_roundtrip(fixtures.%s())' % low, 'true')
    t('audio.format_of(fixtures.%s())' % low, '"mp3"')
    rule('_%s_done' % low, '() Bool', 'true')

# ---- errors
w('// bad input: a typed error, never a crash')
cases = [
    ('Bytes("")', None), ('Bytes("a")', None), ('Bytes("abc")', None), ('Bytes("hello world, this is not audio")', None), ('Bytes("RIFF")', None),
    ('Bytes("RIFF....WAVE")', None), ('Bytes("fLaC")', None), ('Bytes("fLaC and then not much of a file")', None), ('Bytes("OggS")', None),
    ('Bytes("OggS and then not much of a file")', None), ('Bytes("ID3")', None), ('Bytes("ID3 and then nothing like a tag")', None),
    ('Bytes([255, 251, 144, 0]).or(Bytes(""))', None), ('Bytes([0, 0, 0, 0, 0, 0, 0, 0]).or(Bytes(""))', None),
]
for expr, _ in cases:
    w('>> _kind(%s) != "ok"' % expr)
w('>> _kind(Bytes("")) == "BadData"')
w('>> _kind(Bytes("abc")) == "BadData"')
w('>> _kind(Bytes("hello world, this is not audio")) == "Unsupported"')
w('>> _kind(Bytes("RIFF")) == "Unsupported"')
w('>> _kind(Bytes("fLaC")) == "BadData"')
w('>> _kind(Bytes("OggS and then not much of a file")) == "BadData"')
w('>> _kind(Bytes("ID3 and then nothing like a tag")) == "BadData"')
rule('_errors_done', '() Bool', 'true')
w('// Ogg that is not Vorbis is Unsupported, not BadData')
w('>> _kind(fixtures.ogg_opus()) == "Unsupported"')
w('>> _kind(fixtures.ogg_flac()) == "Unsupported"')
rule('_ogg_other_done', '() Bool', 'true')

# ---- truncation of each format at chosen lengths
w('// cut short: WAV and FLAC are errors (their header promises frames), MP3 returns the whole frames, Ogg what it could decode')
for low in ('wav_mono16', 'wav_stereo16', 'flac_mono', 'flac_stereo'):
    n = len(fx(low.upper()))
    for k in (0, 3, 11, 12, 20, 33, 43, n // 2, n - 2, n - 1):
        w('>> _kind(_cut(fixtures.%s(), %d)) != "ok"' % (low, k))
    t('_kind(_cut(fixtures.%s(), %d))' % (low, len(fx(low.upper()))), '"ok"')
rule('_truncated_done', '() Bool', 'true')

# ---- limits
w('// the frame limit: checked while decoding, so a tiny file cannot claim a huge result')
for low, n in [('wav_mono16', 64), ('flac_mono', 400), ('ogg_mono', 800), ('mp3_mono', 5760), ('wav_stereo16', 64)]:
    t('_kind_limit(fixtures.%s(), %d)' % (low, n), '"ok"')
    t('_kind_limit(fixtures.%s(), %d)' % (low, n - 1), '"TooBig"')
    t('_kind_limit(fixtures.%s(), 1)' % low, '"TooBig"')
    t('_kind_limit(fixtures.%s(), 0)' % low, '"TooBig"')
t('_kind_limit(fixtures.wav_mono16(), -7)', '"TooBig"')
t('_kind_limit(fixtures.wav_empty(), 1)', '"ok"')
rule('_limits_done', '() Bool', 'true')

# ---- encode_wav
w('// encode_wav: a 44 byte header, 16-bit PCM, little-endian')
def le(n, k): return [(n >> (8 * i)) & 255 for i in range(k)]
t('audio.encode_wav(_dec(fixtures.wav_mono16())).or(Bytes("")).len', 44 + 128)
t('audio.encode_wav(_dec(fixtures.wav_stereo16())).or(Bytes("")).len', 44 + 256)
t('audio.encode_wav(_dec(fixtures.wav_mono16())).or(Bytes(""))[0..12].to_list', str([82, 73, 70, 70] + le(36 + 128, 4) + [87, 65, 86, 69]))
t('audio.encode_wav(_dec(fixtures.wav_stereo16())).or(Bytes(""))[20..36].to_list', str([1, 0, 2, 0] + le(22050, 4) + le(22050 * 4, 4) + [4, 0, 16, 0]))
t('audio.encode_wav(_dec(fixtures.wav_mono16())).or(Bytes(""))[36..44].to_list', str([100, 97, 116, 97] + le(128, 4)))
t('audio.encode_wav(_dec(fixtures.wav_mono16())).or(Bytes("")) == fixtures.wav_mono16()', 'true')
t('audio.encode_wav(_dec(fixtures.wav_stereo16())).or(Bytes("")) == fixtures.wav_stereo16()', 'true')
t('audio.encode_wav(audio.Audio(1, 8000, 0, Bytes(""))).or(Bytes("")).len', 44)
t('_info(audio.encode_wav(audio.Audio(1, 8000, 0, Bytes(""))).or(Bytes("")))', '"1 8000 0"')
t('audio.encode_wav(audio.Audio(1, 8000, 3, Bytes(""))).is_fail', 'true')
t('audio.encode_wav(audio.Audio(0, 8000, 0, Bytes(""))).is_fail', 'true')
t('audio.encode_wav(audio.Audio(1, 0, 0, Bytes(""))).is_fail', 'true')
t('audio.encode_wav(audio.Audio(2, 8000, 1, Bytes([1, 2, 3]).or(Bytes("")))).is_fail', 'true')
rule('_encode_done', '() Bool', 'true')

# ---- helpers
w('// helpers, against a Python model of what each is documented to do')
st, _ = sfread('WAV_STEREO16')
mono = [((sum(fr) + 1) // 2 if sum(fr) >= 0 else -((-sum(fr) + 1) // 2)) for fr in st]
for f in (0, 1, 2, 31, 63):
    t('_s(audio.to_mono(_dec(fixtures.wav_stereo16())).or(audio.Audio(0, 0, 0, Bytes(""))), %d, 0)' % f, mono[f])
t('audio.to_mono(_dec(fixtures.wav_stereo16())).or(audio.Audio(0, 0, 0, Bytes(""))).channels', 1)
t('audio.to_mono(_dec(fixtures.wav_stereo16())).or(audio.Audio(0, 0, 0, Bytes(""))).rate', 22050)
t('audio.to_mono(_dec(fixtures.wav_stereo16())).or(audio.Audio(0, 0, 0, Bytes(""))).frames', 64)
t('audio.to_mono(_dec(fixtures.wav_mono16())) == Pass(_dec(fixtures.wav_mono16()))', 'true')
t('audio.to_mono(audio.Audio(2, 8000, 1, Bytes([255, 255, 0, 0]).or(Bytes("")))).or(audio.Audio(0, 0, 0, Bytes(""))).samples.to_list', '[255, 255]')
t('audio.to_mono(audio.Audio(2, 8000, 1, Bytes([100, 0, 100, 0]).or(Bytes("")))).or(audio.Audio(0, 0, 0, Bytes(""))).samples.to_list', '[100, 0]')
t('_s(audio.to_mono(audio.Audio(2, 8000, 1, Bytes([255, 255, 254, 255]).or(Bytes("")))).or(audio.Audio(0, 0, 0, Bytes(""))), 0, 0)', -2)
t('_s(audio.to_mono(audio.Audio(2, 8000, 1, Bytes([1, 0, 2, 0]).or(Bytes("")))).or(audio.Audio(0, 0, 0, Bytes(""))), 0, 0)', 2)
t('_s(audio.to_mono(audio.Audio(2, 8000, 1, Bytes([255, 127, 255, 127]).or(Bytes("")))).or(audio.Audio(0, 0, 0, Bytes(""))), 0, 0)', 32767)
t('audio.to_mono(audio.Audio(2, 8000, 3, Bytes(""))).is_fail', 'true')
t('audio.to_mono(_dec(fixtures.wav_8ch())).or(audio.Audio(0, 0, 0, Bytes(""))).frames', 4)
rule('_mono_done', '() Bool', 'true')

m = sfread('WAV_MONO16')[0]
for f, k in [(1, 0.5), (1, 2.0), (2, 3.0), (3, -1.0), (4, 0.0), (5, 1.0), (2, 0.25), (6, 10.0), (7, -10.0)]:
    exp = max(-32768, min(32767, rnd(m[f][0] * k)))
    t('_s(audio.gain(_dec(fixtures.wav_mono16()), %s).or(audio.Audio(0, 0, 0, Bytes(""))), %d, 0)' % (repr(k), f), exp)
t('audio.gain(_dec(fixtures.wav_mono16()), 1.0) == Pass(_dec(fixtures.wav_mono16()))', 'true')
t('audio.gain(_dec(fixtures.wav_mono16()), 0.5).or(audio.Audio(0, 0, 0, Bytes(""))).frames', 64)
t('audio.gain(_dec(fixtures.wav_mono16()), 0.5).or(audio.Audio(0, 0, 0, Bytes(""))).rate', 8000)
t('audio.gain(audio.Audio(1, 8000, 3, Bytes("")), 2.0).is_fail', 'true')
t('audio.gain(audio.Audio(1, 8000, 0, Bytes("")), 2.0).or(audio.Audio(0, 0, 9, Bytes(""))).frames', 0)
t('audio.gain(audio.Audio(1, 8000, 1, Bytes([1, 0]).or(Bytes(""))), 1000000000.0).is_fail', 'true')
t('_s(audio.gain(audio.Audio(1, 8000, 1, Bytes([3, 0]).or(Bytes(""))), 0.5).or(audio.Audio(0, 0, 0, Bytes(""))), 0, 0)', 2)
t('_s(audio.gain(audio.Audio(1, 8000, 1, Bytes([253, 255]).or(Bytes(""))), 0.5).or(audio.Audio(0, 0, 0, Bytes(""))), 0, 0)', -2)
rule('_gain_done', '() Bool', 'true')

def resample(frames, ch, rin, rout):
    n = len(frames)
    if n == 0: return []
    of = (n * rout + rin // 2) // rin
    of = max(of, 1); out = []
    for i in range(of):
        num = i * rin; i0 = num // rout; fr = (num % rout) / float(rout)
        if i0 >= n: i0 = n - 1; fr = 0.0
        i1 = i0 + 1 if i0 + 1 < n else i0
        out.append([rnd(frames[i0][k] + (frames[i1][k] - frames[i0][k]) * fr) for k in range(ch)])
    return out
for rate in (4000, 8000, 11025, 16000, 44100, 7999, 1):
    r = resample(m, 1, 8000, rate)
    t('audio.resample(_dec(fixtures.wav_mono16()), %d).or(audio.Audio(0, 0, 0, Bytes(""))).frames' % rate, len(r))
    for f in sorted(set(x for x in [0, 1, len(r) // 3, len(r) // 2, len(r) - 1] if x < len(r))):
        t('_s(audio.resample(_dec(fixtures.wav_mono16()), %d).or(audio.Audio(0, 0, 0, Bytes(""))), %d, 0)' % (rate, f), r[f][0])
r = resample(st, 2, 22050, 8000)
t('audio.resample(_dec(fixtures.wav_stereo16()), 8000).or(audio.Audio(0, 0, 0, Bytes(""))).frames', len(r))
for f in (0, 5, len(r) - 1):
    for c in (0, 1):
        t('_s(audio.resample(_dec(fixtures.wav_stereo16()), 8000).or(audio.Audio(0, 0, 0, Bytes(""))), %d, %d)' % (f, c), r[f][c])
t('audio.resample(_dec(fixtures.wav_stereo16()), 8000).or(audio.Audio(0, 0, 0, Bytes(""))).rate', 8000)
t('audio.resample(_dec(fixtures.wav_stereo16()), 8000).or(audio.Audio(0, 0, 0, Bytes(""))).channels', 2)
t('audio.resample(_dec(fixtures.wav_mono16()), 8000) == Pass(_dec(fixtures.wav_mono16()))', 'true')
t('audio.resample(audio.Audio(1, 8000, 0, Bytes("")), 16000).or(audio.Audio(0, 0, 9, Bytes(""))).frames', 0)
t('audio.resample(audio.Audio(1, 8000, 0, Bytes("")), 16000).or(audio.Audio(0, 0, 9, Bytes(""))).rate', 16000)
t('audio.resample(_dec(fixtures.wav_mono16()), 768001).is_fail', 'true')
t('audio.resample(_dec(fixtures.wav_mono16()), -1).is_fail', 'true')
t('audio.resample(audio.Audio(1, 8000, 3, Bytes("")), 16000).is_fail', 'true')
t('audio.resample(audio.Audio(1, 8000, 1, Bytes([5, 0]).or(Bytes(""))), 48000).or(audio.Audio(0, 0, 0, Bytes(""))).frames', 6)
t('_s(audio.resample(audio.Audio(1, 8000, 1, Bytes([5, 0]).or(Bytes(""))), 48000).or(audio.Audio(0, 0, 0, Bytes(""))), 5, 0)', 5)
rule('_resample_done', '() Bool', 'true')

for lo, hi in [(0, 64), (10, 20), (63, 64), (0, 0), (5, 5), (-3, 4), (60, 99), (30, 10), (64, 70), (-9, -2)]:
    l2, h2 = max(0, lo), min(64, hi); h2 = max(h2, l2)
    t('audio.slice(_dec(fixtures.wav_mono16()), %d, %d).or(audio.Audio(0, 0, 9, Bytes(""))).frames' % (lo, hi), h2 - l2)
    if h2 > l2:
        t('_s(audio.slice(_dec(fixtures.wav_mono16()), %d, %d).or(audio.Audio(0, 0, 9, Bytes(""))), 0, 0)' % (lo, hi), m[l2][0])
        t('_s(audio.slice(_dec(fixtures.wav_mono16()), %d, %d).or(audio.Audio(0, 0, 9, Bytes(""))), %d, 0)' % (lo, hi, h2 - l2 - 1), m[h2 - 1][0])
for lo, hi in [(0, 2), (10, 11), (62, 64)]:
    t('_s(audio.slice(_dec(fixtures.wav_stereo16()), %d, %d).or(audio.Audio(0, 0, 9, Bytes(""))), 0, 1)' % (lo, hi), st[lo][1])
t('audio.slice(_dec(fixtures.wav_stereo16()), 2, 6).or(audio.Audio(0, 0, 9, Bytes(""))).samples.len', 16)
t('audio.slice(_dec(fixtures.wav_stereo16()), 2, 6).or(audio.Audio(0, 0, 9, Bytes(""))).channels', 2)
t('audio.slice(_dec(fixtures.wav_stereo16()), 2, 6).or(audio.Audio(0, 0, 9, Bytes(""))).rate', 22050)
t('audio.slice(audio.Audio(1, 8000, 3, Bytes("")), 0, 1).is_fail', 'true')
t('audio.slice(_dec(fixtures.wav_mono16()), 0, 64) == Pass(_dec(fixtures.wav_mono16()))', 'true')
rule('_slice_done', '() Bool', 'true')

t('audio.silence(2, 8000, 100).or(audio.Audio(0, 0, 0, Bytes(""))).samples.len', 400)
t('audio.silence(2, 8000, 100).or(audio.Audio(0, 0, 0, Bytes(""))).frames', 100)
t('audio.silence(2, 8000, 100).or(audio.Audio(0, 0, 0, Bytes(""))).samples.to_list.sum', 0)
t('audio.silence(0, 8000, 100).is_fail', 'true')
t('audio.silence(9, 8000, 100).is_fail', 'true')
t('audio.silence(1, 0, 100).is_fail', 'true')
t('audio.silence(1, 8000, 536870913).is_fail', 'true')
t('audio.duration(audio.silence(1, 8000, 4000).or(audio.Audio(0, 0, 0, Bytes("")))) == 0.5', 'true')
t('audio.duration(_dec(fixtures.wav_stereo16())) == 64.0 / 22050.0', 'true')
t('audio.duration(_dec(fixtures.flac_stereo())) == 400.0 / 44100.0', 'true')
t('audio.make(2, 8000, fixtures.wav_mono16()[44..172]).or(audio.Audio(0, 0, 0, Bytes(""))).frames', 32)
t('audio.make(1, 8000, fixtures.wav_mono16()[44..172]) == Pass(audio.Audio(1, 8000, 64, fixtures.wav_mono16()[44..172]))', 'true')
t('audio.make(1, 8000, fixtures.wav_mono16()[44..171]).is_fail', 'true')
t('audio.make(3, 8000, fixtures.wav_mono16()[44..172]).is_fail', 'true')
t('audio.make(1, 800000, fixtures.wav_mono16()[44..172]).is_fail', 'true')
t('audio.valid(_dec(fixtures.wav_mono16()))', 'true')
t('audio.valid(_dec(fixtures.flac_stereo()))', 'true')
t('audio.valid(_dec(fixtures.ogg_stereo()))', 'true')
t('audio.valid(_dec(fixtures.mp3_stereo()))', 'true')
rule('_make_done', '() Bool', 'true')

# ---- fuzz
w('// sweeps: every prefix, then 300 byte changes, of each format; a crash, hang or runaway allocation would end the run. Only the whole WAV or')
w('// FLAC decodes as a prefix; MP3 decodes from any whole frame on; nothing ever decodes to an Audio that is not valid().')
for low in ('wav_mono16', 'wav_stereo16', 'wav_s24', 'flac_mono', 'flac_stereo', 'ogg_mono', 'mp3_mono', 'mp3_stereo'):
    t('_prefix_invalid(fixtures.%s())' % low, 0)
    t('_flip_run(fixtures.%s(), 300)[1]' % low, 0)
    t('_flip_run(fixtures.%s(), 300)[2]' % low, 300)
for low in ('wav_mono16', 'wav_stereo16', 'wav_s24', 'flac_mono', 'flac_stereo'):
    t('_prefix_passes(fixtures.%s())' % low, 1)
w('// cut-off Ogg and MP3 decode once the headers are whole and give the frames before the cut (88 of the 2805 prefixes of ogg_mono, 939 of the 1046 of mp3_mono)')
t('_prefix_passes(fixtures.ogg_mono())', 88)
t('_prefix_passes(fixtures.mp3_mono())', 939)
t('_prefix_passes(fixtures.mp3_stereo())', 766)
rule('_fuzz_done', '() Bool', 'true')

w('// the same sweep on the bigger Ogg (4807 bytes: every prefix)')
t('_prefix_invalid(fixtures.ogg_stereo())', 0)
t('_flip_run(fixtures.ogg_stereo(), 300)[2]', 300)
rule('_fuzz_ogg_done', '() Bool', 'true')

sys.stdout.write('\n'.join(out) + '\n')
