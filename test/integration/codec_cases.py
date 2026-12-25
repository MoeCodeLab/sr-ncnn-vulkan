"""Isolated pure-CPU codec regression cases for ``run_tests.py --suite codec``.

Every case runs in an isolated worker subprocess without calling ``init()`` or
``initSet()``, validating no-Vulkan independence, ``probe()``, enhanced
``decodeRaw()``, ``AnimDecoder``, AVIF/AVIS codec paths, ICC->sRGB CMS,
decompression bomb guards, and multithreaded GIL release.
"""

from concurrent.futures import ThreadPoolExecutor
import gc
import glob
import io
import json
import os
from pathlib import Path
import struct
import sys
import threading
import time

from PIL import Image

REPO_ROOT = Path(__file__).resolve().parents[2]
LIBAVIF_DATA_DIR = REPO_ROOT / 'src' / 'libavif' / 'tests' / 'data'
LIBJXL_ICC_DIR = REPO_ROOT / 'src' / 'libjxl' / 'testdata' / 'external' / 'Compact-ICC-Profiles' / 'profiles'

CODEC_CASE_NAMES = (
    'codec_no_vulkan_and_version',
    'codec_probe_all_formats',
    'codec_decode_raw_formats_and_scaling',
    'codec_convert_error_codes_and_avif',
    'codec_jpeg_dct_and_icc_cms',
    'codec_avif_golden_corpus',
    'codec_anim_decoder_backends',
    'codec_anim_decoder_robustness',
    'codec_concurrency_and_gil',
)


def make_codec_cases():
    return [dict(name=name, suite='codec', codec_test=name) for name in CODEC_CASE_NAMES]


def _make_base_samples(sr):
    img_rgb = Image.new('RGB', (48, 24), (200, 100, 50))
    img_rgba = Image.new('RGBA', (48, 24), (200, 100, 50, 128))
    bufs = {}
    for fmt, pil_fmt, im in (
        ('jpg', 'JPEG', img_rgb),
        ('png', 'PNG', img_rgba),
        ('bmp', 'BMP', img_rgb),
        ('webp', 'WEBP', img_rgba),
    ):
        b = io.BytesIO()
        im.save(b, format=pil_fmt)
        bufs[fmt] = b.getvalue()

    # 32-bit BGRA BMP with alpha mask
    b_bmp32 = io.BytesIO()
    img_rgba.save(b_bmp32, format='BMP')
    bufs['bmp32'] = b_bmp32.getvalue()

    f1 = Image.new('RGBA', (48, 24), (255, 0, 0, 255))
    f2 = Image.new('RGBA', (48, 24), (0, 255, 0, 255))
    f3 = Image.new('RGBA', (48, 24), (0, 0, 255, 255))
    b = io.BytesIO()
    f1.save(b, format='GIF', save_all=True, append_images=[f2, f3], duration=[50, 80, 110], loop=2)
    bufs['gif_ani'] = b.getvalue()
    bufs['webp_ani'] = sr.convert(bufs['gif_ani'], 'webp')['data']
    bufs['apng_ani'] = sr.convert(bufs['gif_ani'], 'apng')['data']
    bufs['jxl_ani'] = sr.convert(bufs['gif_ani'], 'jxl')['data']
    bufs['jxl_static'] = sr.convert(bufs['png'], 'jxl')['data']

    avif_ani_path = LIBAVIF_DATA_DIR / 'colors-animated-8bpc-alpha-exif-xmp.avif'
    avif_ani12_path = LIBAVIF_DATA_DIR / 'colors-animated-12bpc-keyframes-0-2-3.avif'
    bufs['avif_ani'] = avif_ani_path.read_bytes()
    bufs['avif_ani12'] = avif_ani12_path.read_bytes()
    return bufs


def _test_no_vulkan_and_version(sr, directory):
    ver = sr.getVersion()
    assert isinstance(ver, str) and ver.startswith('3.2'), f'Unexpected version: {ver!r}'
    assert isinstance(sr.HAS_AVIF_ENCODE, bool), 'HAS_AVIF_ENCODE must be bool'
    imports = []
    if sys.platform == 'win32':
        pyd = Path(sr.__file__)
        data = pyd.read_bytes()
        pe = struct.unpack_from('<I', data, 0x3C)[0]
        nsec = struct.unpack_from('<H', data, pe + 6)[0]
        opthdr = pe + 24
        dd_off = opthdr + (112 if struct.unpack_from('<H', data, opthdr)[0] == 0x20B else 96)
        imp_rva, _ = struct.unpack_from('<II', data, dd_off + 8)
        sec_off = opthdr + struct.unpack_from('<H', data, pe + 20)[0]
        secs = [struct.unpack_from('<8sIIIIIIHHI', data, sec_off + i * 40) for i in range(nsec)]

        def rva2off(rva):
            for s in secs:
                if s[2] <= rva < s[2] + max(s[1], s[3]):
                    return rva - s[2] + s[4]
            return None

        off = rva2off(imp_rva)
        while off is not None:
            _, _, _, nr, _ = struct.unpack_from('<IIIII', data, off)
            if not nr:
                break
            noff = rva2off(nr)
            imports.append(data[noff:data.index(b'\0', noff)].decode().lower())
            off += 20
        assert 'vulkan-1.dll' not in imports, f'Unexpected vulkan-1.dll hard import: {imports}'
    return {'version': ver, 'has_avif_encode': sr.HAS_AVIF_ENCODE, 'pe_imports': len(imports)}


def _test_probe_all_formats(sr, directory):
    bufs = _make_base_samples(sr)
    cases = [
        ('jpg', bufs['jpg'], 'jpg', False, 1, 1),
        ('png', bufs['png'], 'png', False, 1, 1),
        ('bmp', bufs['bmp'], 'bmp', False, 1, 1),
        ('webp', bufs['webp'], 'webp', False, 1, 1),
        ('jxl_static', bufs['jxl_static'], 'jxl', False, 1, 1),
        ('gif_ani', bufs['gif_ani'], 'gif', True, 3, 3),
        ('webp_ani', bufs['webp_ani'], 'webp', True, 3, 3),
        ('apng_ani', bufs['apng_ani'], 'apng', True, 3, 3),
        ('jxl_ani', bufs['jxl_ani'], 'jxl', True, 0, 3),
        ('avif_ani', bufs['avif_ani'], 'avif', True, 5, 0),
    ]
    max_ms = 0.0
    for name, raw, fmt, is_anim, frames, loop in cases:
        t0 = time.perf_counter()
        p = sr.probe(raw)
        elapsed_ms = (time.perf_counter() - t0) * 1000.0
        max_ms = max(max_ms, elapsed_ms)
        assert p['errorCode'] == 'ok', f'{name}: {p}'
        assert p['format'] == fmt, f'{name}: {p["format"]} != {fmt}'
        assert p['isAnimated'] is is_anim, f'{name}: isAnimated={p["isAnimated"]}'
        assert p['frameCount'] == frames, f'{name}: frameCount={p["frameCount"]} != {frames}'
        assert p['loopCount'] == loop, f'{name}: loopCount={p["loopCount"]} != {loop}'

    assert sr.probe(b'')['errorCode'] == 'invalid_arg'
    assert sr.probe(b'not_an_image_at_all_123456')['errorCode'] == 'unsupported'
    assert sr.probe(bufs['png'][:12])['errorCode'] == 'io_error'
    return {'checked_formats': len(cases), 'max_probe_ms': round(max_ms, 3)}


def _test_decode_raw_formats_and_scaling(sr, directory):
    bufs = _make_base_samples(sr)
    r_bgra = sr.decodeRaw(bufs['png'], pixelFormat='BGRA')
    assert r_bgra['errorCode'] == 'ok' and r_bgra['pixelFormat'] == 'bgra'
    assert list(r_bgra['data'][:4]) == [50, 100, 200, 128]

    r_rgb = sr.decodeRaw(bufs['png'], pixelFormat='rgb')
    assert r_rgb['channels'] == 3
    assert list(r_rgb['data'][:3]) == [
        (200 * 128 + 127) // 255,
        (100 * 128 + 127) // 255,
        (50 * 128 + 127) // 255,
    ]
    assert sr.decodeRaw(bufs['jpg'], pixelFormat='auto_bgra')['pixelFormat'] == 'rgb'
    assert sr.decodeRaw(bufs['png'], pixelFormat='auto_bgra')['pixelFormat'] == 'bgra'

    r_scale = sr.decodeRaw(bufs['png'], maxWidth=24, maxHeight=20)
    assert (r_scale['width'], r_scale['height']) == (24, 12)
    r_noscale = sr.decodeRaw(bufs['png'], maxWidth=200, maxHeight=200)
    assert (r_noscale['width'], r_noscale['height']) == (48, 24)

    # Animated inputs decode first frame only while marking isAnimated=True
    for key in ('gif_ani', 'webp_ani', 'apng_ani', 'jxl_ani', 'avif_ani'):
        r_ani = sr.decodeRaw(bufs[key], pixelFormat='rgba')
        assert r_ani['errorCode'] == 'ok' and r_ani['data'] and r_ani['isAnimated'] is True, f'{key}: {r_ani}'

    assert sr.decodeRaw(bufs['png'], pixelFormat='cmyk')['errorCode'] == 'invalid_arg'

    assert sr.setMaxDecodePixels(500) == 0
    try:
        assert sr.decodeRaw(bufs['png'])['errorCode'] == 'oom'
    finally:
        assert sr.setMaxDecodePixels(0) == 0
    assert sr.decodeRaw(bufs['png'])['errorCode'] == 'ok'
    return {'pixel_formats_checked': 5, 'animated_first_frame_checked': 5}


def _test_convert_error_codes_and_avif(sr, directory):
    bufs = _make_base_samples(sr)
    r_gif = sr.convert(bufs['png'], 'gif')
    assert isinstance(r_gif, dict) and r_gif['data'] is None and r_gif['errorCode'] == 'unsupported'
    r_xyz = sr.convert(bufs['png'], 'xyz')
    assert isinstance(r_xyz, dict) and r_xyz['data'] is None and r_xyz['errorCode'] == 'invalid_arg'
    r_empty = sr.convert(b'', 'png')
    assert r_empty is None and sr.getLastError()
    r_trunc = sr.convert(bufs['png'][:12], 'webp')
    assert isinstance(r_trunc, dict) and r_trunc['data'] is None and r_trunc['errorCode'] == 'io_error'

    assert sr.setAvifQuality(0) == -1
    assert sr.setAvifQuality(101) == -1
    assert sr.setAvifSpeed(-1) == -1
    assert sr.setAvifSpeed(11) == -1
    assert sr.setAvifSpeed(8) == 0

    if not sr.HAS_AVIF_ENCODE:
        r_no_enc = sr.convert(bufs['png'], 'avif')
        assert isinstance(r_no_enc, dict) and r_no_enc['data'] is None and r_no_enc['errorCode'] == 'unsupported'
        r_fb = sr.convert(bufs['avif_ani'], '')
        assert isinstance(r_fb, dict) and r_fb['errorCode'] == 'ok' and r_fb['format'] == 'webp'
        sr.setAvifSpeed(6)
        return {'has_avif_encode': False, 'fallback_format': r_fb['format']}

    assert sr.setAvifQuality(80) == 0
    c_lossy = sr.convert(bufs['png'], 'avif')
    assert c_lossy['errorCode'] == 'ok' and c_lossy['format'] == 'avif' and c_lossy['bitDepth'] == 8

    assert sr.setAvifQuality(100) == 0
    c_ll = sr.convert(bufs['png'], 'avif')
    assert c_ll['errorCode'] == 'ok'
    r_ll = sr.decodeRaw(c_ll['data'], pixelFormat='rgba')
    assert list(r_ll['data'][:4]) == [200, 100, 50, 128]

    assert sr.setAvifQuality(85) == 0
    png16 = sr.convert(bufs['avif_ani12'], 'png')
    assert png16['bitDepth'] == 16
    c_a12 = sr.convert(png16['data'], 'avif')
    assert c_a12['errorCode'] == 'ok' and c_a12['bitDepth'] == 12
    assert sr.probe(c_a12['data'])['bitDepth'] == 12

    assert sr.setAvifQuality(80) == 0
    c_avis = sr.convert(bufs['gif_ani'], 'avif')
    assert c_avis['errorCode'] == 'ok' and c_avis['isAnimated'] is True
    p_avis = sr.probe(c_avis['data'])
    assert (p_avis['format'], p_avis['frameCount'], p_avis['loopCount']) == ('avif', 3, 3)
    sr.setAvifSpeed(6)
    return {'has_avif_encode': True, 'avif12_bytes': len(c_a12['data']), 'avis_bytes': len(c_avis['data'])}


def _test_jpeg_dct_and_icc_cms(sr, directory):
    big_img = Image.new('RGB', (2048, 1024), (60, 140, 220))
    b = io.BytesIO()
    big_img.save(b, format='JPEG', quality=95)
    r_dct = sr.decodeRaw(b.getvalue(), maxWidth=512, pixelFormat='rgb')
    assert r_dct['errorCode'] == 'ok'
    assert (r_dct['origWidth'], r_dct['origHeight']) == (2048, 1024)
    assert (r_dct['width'], r_dct['height']) == (512, 256)

    exif = Image.Exif()
    exif[0x0112] = 6
    b6 = io.BytesIO()
    big_img.save(b6, format='JPEG', quality=95, exif=exif.tobytes())
    r_dct6 = sr.decodeRaw(b6.getvalue(), maxWidth=256, pixelFormat='rgb')
    assert r_dct6['errorCode'] == 'ok'
    assert (r_dct6['origWidth'], r_dct6['origHeight']) == (1024, 2048)
    assert (r_dct6['width'], r_dct6['height']) == (256, 512)

    tall_img = Image.new('RGB', (801, 2000), (80, 120, 200))
    bt = io.BytesIO()
    tall_img.save(bt, format='JPEG', quality=95)
    r_tall = sr.decodeRaw(bt.getvalue(), maxEdge=500, pixelFormat='rgb')
    assert (r_tall['origWidth'], r_tall['origHeight']) == (801, 2000)
    assert (r_tall['width'], r_tall['height']) == (200, 500)

    cms_checked = False
    p3_iccs = sorted(LIBJXL_ICC_DIR.glob('*P3*.icc'))
    srgb_path = LIBJXL_ICC_DIR / 'sRGB-v2-micro.icc'
    if p3_iccs and srgb_path.is_file():
        srgb_icc = srgb_path.read_bytes()
        p3_icc = p3_iccs[0].read_bytes()
        im = Image.new('RGB', (16, 16), (200, 60, 60))
        bs, bp = io.BytesIO(), io.BytesIO()
        im.save(bs, format='PNG', icc_profile=srgb_icc)
        im.save(bp, format='PNG', icc_profile=p3_icc)
        px_srgb = list(sr.decodeRaw(bs.getvalue(), pixelFormat='rgb')['data'][:3])
        px_p3 = list(sr.decodeRaw(bp.getvalue(), pixelFormat='rgb')['data'][:3])
        assert px_srgb == [200, 60, 60]
        assert px_p3 != px_srgb and px_p3[0] > px_srgb[0]

        f1_p3 = Image.new('RGBA', (16, 16), (200, 60, 60, 255))
        f2_p3 = Image.new('RGBA', (16, 16), (60, 200, 60, 255))
        bw = io.BytesIO()
        f1_p3.save(bw, format='WEBP', save_all=True, append_images=[f2_p3], duration=[50, 50], icc_profile=p3_icc)
        webp_p3 = bw.getvalue()
        raw_p3 = list(sr.decodeRaw(webp_p3, pixelFormat='rgb')['data'][:3])
        with sr.AnimDecoder(webp_p3, pixelFormat='rgb') as dec:
            fr0 = dec.nextFrame()
            assert fr0 is not None
            anim_p3 = list(fr0['data'][:3])
        assert raw_p3 == anim_p3
        cms_checked = True
    return {'dct_cases': 3, 'cms_checked': cms_checked}


def _test_avif_golden_corpus(sr, directory):
    files = sorted(glob.glob(str(LIBAVIF_DATA_DIR / '*.avif')))
    assert files, f'No golden AVIF files found under {LIBAVIF_DATA_DIR}'
    passed = 0
    rejected_safely = 0
    for path in files:
        name = os.path.basename(path)
        raw = Path(path).read_bytes()
        if any(k in name.lower() for k in ('invalid', 'corrupt', 'bad', 'truncated', 'noispe', 'clop_irot_imor')):
            # Must never crash even on negative/malformed samples
            sr.probe(raw)
            sr.decodeRaw(raw, pixelFormat='bgra')
            rejected_safely += 1
            continue
        p = sr.probe(raw)
        if p['errorCode'] != 'ok':
            rejected_safely += 1
            continue
        r = sr.decodeRaw(raw, pixelFormat='bgra')
        assert r['errorCode'] == 'ok', f'{name}: {r}'
        assert (r['width'], r['height']) == (p['width'], p['height']), f'{name}: size mismatch'
        assert r['bitDepth'] == p['bitDepth'], f'{name}: bitDepth mismatch'
        passed += 1
    assert passed >= 30, f'Expected >= 30 valid golden AVIFs, got {passed}'
    return {'golden_passed': passed, 'negative_or_skipped': rejected_safely}


def _test_anim_decoder_backends(sr, directory):
    bufs = _make_base_samples(sr)
    for name, raw, fmt, min_frames in (
        ('gif', bufs['gif_ani'], 'gif', 3),
        ('webp', bufs['webp_ani'], 'webp', 3),
        ('apng', bufs['apng_ani'], 'apng', 3),
        ('jxl', bufs['jxl_ani'], 'jxl', 3),
        ('avif8', bufs['avif_ani'], 'avif', 5),
        ('avif12', bufs['avif_ani12'], 'avif', 5),
        ('static_png', bufs['png'], 'png', 1),
    ):
        with sr.AnimDecoder(raw, pixelFormat='bgra') as dec:
            assert dec.isValid, f'{name}: {dec.errorCode} {dec.error}'
            assert dec.format == fmt, f'{name}: {dec.format} != {fmt}'
            r1 = []
            while True:
                fr = dec.nextFrame()
                if fr is None:
                    break
                assert fr['errorCode'] == 'ok', f'{name}: {fr}'
                r1.append((fr['data'], fr['durationMs']))
            assert len(r1) >= min_frames, f'{name}: frames={len(r1)} < {min_frames}'
            assert dec.reset() is True, f'{name}: reset failed'
            r2 = []
            while True:
                fr = dec.nextFrame()
                if fr is None:
                    break
                r2.append((fr['data'], fr['durationMs']))
            assert r1 == r2, f'{name}: reset roundtrip mismatch'
            assert dec.setTargetSize(maxWidth=20, maxHeight=20) is True
            assert dec.setTargetSize(maxWidth=-1) is False
        # Idempotent close check
        dec.close()

    # 100 create/destroy iterations to catch leaks or double-frees
    for i in range(100):
        with sr.AnimDecoder(bufs['avif_ani'] if i % 2 == 0 else bufs['apng_ani'], pixelFormat='bgra') as d:
            assert d.isValid
            fr = d.nextFrame()
            assert fr is not None and fr['errorCode'] == 'ok'
    gc.collect()
    return {'backends_checked': 7, 'lifecycle_iterations': 100}


def _test_anim_decoder_robustness(sr, directory):
    bufs = _make_base_samples(sr)
    dec = sr.AnimDecoder(bufs['avif_ani'], pixelFormat='bgra')
    assert dec.isValid
    errors = []

    def reader():
        try:
            for _ in range(40):
                fr = dec.nextFrame()
                if fr is None:
                    dec.reset()
        except Exception as exc:
            errors.append(exc)

    def reiniter():
        try:
            for i in range(20):
                dec.__init__(bufs['apng_ani'] if (i % 2 == 0) else bufs['gif_ani'], pixelFormat='bgra')
        except Exception as exc:
            errors.append(exc)

    t1 = threading.Thread(target=reader)
    t2 = threading.Thread(target=reiniter)
    t1.start()
    t2.start()
    t1.join()
    t2.join()
    assert not errors, f'Concurrent reinit errors: {errors}'

    dec.__init__(b'not an image')
    assert not dec.isValid
    assert dec.format == ''
    assert (dec.width, dec.height, dec.origWidth, dec.origHeight) == (0, 0, 0, 0)
    assert dec.errorCode == 'unsupported'
    dec.close()

    trunc_apng = bufs['apng_ani'][:int(len(bufs['apng_ani']) * 0.6)]
    with sr.AnimDecoder(trunc_apng, pixelFormat='bgra') as tdec:
        if tdec.isValid:
            saw_err = False
            for _ in range(10):
                fr = tdec.nextFrame()
                if fr is None:
                    break
                if fr['errorCode'] != 'ok':
                    saw_err = True
                    assert tdec.nextFrame() is None
                    break
            assert saw_err or tdec.nextFrame() is None
    return {'reinit_rounds': 20, 'truncated_apng_safe': True}


def _test_concurrency_and_gil(sr, directory):
    bufs = _make_base_samples(sr)
    samples = [bufs['gif_ani'], bufs['webp_ani'], bufs['apng_ani'], bufs['jxl_ani'], bufs['avif_ani'], bufs['png']]

    def worker(idx):
        raw = samples[idx % len(samples)]
        assert sr.probe(raw)['errorCode'] == 'ok'
        assert sr.decodeRaw(raw, maxEdge=32, pixelFormat='auto_bgra')['errorCode'] == 'ok'
        with sr.AnimDecoder(raw, maxEdge=32, pixelFormat='bgra') as dec:
            assert dec.isValid
            fr = dec.nextFrame()
            assert fr is not None and fr['errorCode'] == 'ok'
        return True

    with ThreadPoolExecutor(max_workers=8) as ex:
        assert all(ex.map(worker, range(240)))

    # GIL release heartbeat check while decoding a 4K image in a background thread
    big = Image.new('RGB', (3840, 2160), (90, 140, 200))
    buf_4k = io.BytesIO()
    big.save(buf_4k, format='PNG')
    png_4k = buf_4k.getvalue()
    done = threading.Event()
    decode_ok = []

    def bg_decode():
        for _ in range(3):
            r = sr.decodeRaw(png_4k, pixelFormat='bgra')
            decode_ok.append(r['errorCode'] == 'ok')
        done.set()

    t = threading.Thread(target=bg_decode)
    t.start()
    ticks = 0
    while not done.is_set():
        ticks += 1
        time.sleep(0.005)
    t.join()
    assert decode_ok and all(decode_ok)
    gc.collect()
    return {'concurrent_ops': 240, 'gil_heartbeat_ticks': ticks}


_DISPATCH = {
    'codec_no_vulkan_and_version': _test_no_vulkan_and_version,
    'codec_probe_all_formats': _test_probe_all_formats,
    'codec_decode_raw_formats_and_scaling': _test_decode_raw_formats_and_scaling,
    'codec_convert_error_codes_and_avif': _test_convert_error_codes_and_avif,
    'codec_jpeg_dct_and_icc_cms': _test_jpeg_dct_and_icc_cms,
    'codec_avif_golden_corpus': _test_avif_golden_corpus,
    'codec_anim_decoder_backends': _test_anim_decoder_backends,
    'codec_anim_decoder_robustness': _test_anim_decoder_robustness,
    'codec_concurrency_and_gil': _test_concurrency_and_gil,
}


def run_codec_case(case, directory):
    from sr_vulkan import sr_vulkan as sr
    name = case['codec_test']
    fn = _DISPATCH[name]
    t0 = time.monotonic()
    info = fn(sr, directory)
    elapsed = time.monotonic() - t0
    details = {
        'codec_test': name,
        'elapsed_seconds': round(elapsed, 4),
        'metrics': [info],
    }
    print('codec_result=' + json.dumps(details, ensure_ascii=False, default=str), flush=True)
    (Path(directory) / 'worker.json').write_text(json.dumps(details, indent=2), encoding='utf-8')
