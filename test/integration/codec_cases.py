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
import math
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
    'codec_convert_slices',
    'codec_gif_encode',
    'codec_extended_formats',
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
    assert isinstance(ver, str) and ver == '3.3.0', f'Unexpected version: {ver!r}'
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
    assert isinstance(r_gif, dict) and r_gif['data'] and r_gif['errorCode'] == 'ok' and r_gif['format'] == 'gif'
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


def _pil_convert_slices(img_data, slices, axis='y'):
    if isinstance(slices, int):
        if slices <= 1:
            return img_data
        order = list(range(slices - 1, -1, -1))
    else:
        order = list(slices)
        if len(order) <= 1 or order == list(range(len(order))):
            return img_data
    num = len(order)
    src = io.BytesIO(img_data)
    src_img = Image.open(src)
    width, height = src_img.size
    des_img = Image.new(src_img.mode, (width, height))
    fmt = src_img.format
    total_dim = width if axis == 'x' else height
    rem = total_dim % num
    copy_dim = math.floor(total_dim / num)
    block = []
    pos = 0
    for i in range(num):
        end = copy_dim * (i + 1)
        if i == num - 1:
            end += rem
        block.append((pos, end))
        pos = end
    dst_pos = 0
    for idx in order:
        start, end = block[idx]
        span = end - start
        if axis == 'x':
            temp_img = src_img.crop((start, 0, end, height))
            des_img.paste(temp_img, (dst_pos, 0, dst_pos + span, height))
        else:
            temp_img = src_img.crop((0, start, width, end))
            des_img.paste(temp_img, (0, dst_pos, width, dst_pos + span))
        dst_pos += span
    src_img.close()
    src.close()
    des = io.BytesIO()
    des_img.save(des, fmt)
    value = des.getvalue()
    des_img.close()
    des.close()
    return value


def _make_row_tagged_png(width, height, mode='RGB'):
    im = Image.new(mode, (width, height))
    px = im.load()
    for y in range(height):
        for x in range(width):
            if mode == 'RGBA':
                px[x, y] = ((y * 3 + x) % 256, (y * 7 + x * 5) % 256, (255 - y - x) % 256, (100 + y) % 256)
            else:
                px[x, y] = ((y * 3 + x) % 256, (y * 7 + x * 5) % 256, (255 - y - x) % 256)
    buf = io.BytesIO()
    im.save(buf, format='PNG')
    return buf.getvalue()


def _test_convert_slices(sr, directory):
    # 1. Pixel-exact parity with PIL: int shorthand, custom 0-based permutations, axis='y' and axis='x'
    cases = [
        (32, 100, 'RGB', 10, 'y'),
        (32, 103, 'RGB', 10, 'y'),
        (17, 11, 'RGB', 4, 'y'),
        (29, 73, 'RGBA', 7, 'y'),
        (16, 5, 'RGB', 10, 'y'),
        (32, 103, 'RGB', [0, 2, 1], 'y'),
        (29, 73, 'RGBA', [6, 2, 5, 0, 4, 1, 3], 'y'),
        (24, 37, 'RGB', (2, 0, 1), 'y'),
        (103, 32, 'RGB', 10, 'x'),
        (37, 25, 'RGBA', [2, 0, 1], 'x'),
        (5, 16, 'RGB', [2, 0, 1, 3, 4, 5], 'x'),
    ]
    for w, h, mode, slices, axis in cases:
        raw = _make_row_tagged_png(w, h, mode)
        expected = _pil_convert_slices(raw, slices, axis=axis)
        res = sr.convertSlices(raw, slices, axis=axis)
        assert res is not None and res['errorCode'] == 'ok', f'Failed {(w, h, mode, slices, axis)}: {res}'
        assert res['format'] == 'png' and res['inFormat'] == 'png'
        assert (res['inWidth'], res['inHeight']) == (w, h)
        assert (res['outWidth'], res['outHeight']) == (w, h)
        got_im = Image.open(io.BytesIO(res['data']))
        exp_im = Image.open(io.BytesIO(expected))
        assert got_im.size == exp_im.size and got_im.mode == exp_im.mode
        assert got_im.tobytes() == exp_im.tobytes(), f'Pixel mismatch for {(w, h, mode, slices, axis)}'

    # Generator iterable support
    raw_png = _make_row_tagged_png(24, 31, 'RGB')
    r_gen = sr.convertSlices(raw_png, (i for i in reversed(range(5))))
    r_int = sr.convertSlices(raw_png, 5)
    assert r_gen['errorCode'] == 'ok' and r_gen['data'] == r_int['data']

    # 2. Identity / no-op fast paths return exact original bytes without re-encoding
    for noop_slices in (1, 0, -5, [], (), (i for i in ()), [0], [0, 1, 2, 3]):
        r_noop = sr.convertSlices(raw_png, noop_slices)
        assert r_noop is not None and r_noop['errorCode'] == 'ok'
        assert r_noop['data'] == raw_png
        assert (r_noop['outWidth'], r_noop['outHeight']) == (24, 31)
        assert r_noop['requestedModelIndex'] == -1

    # Empty slice sequence must still honor format conversion, resize, and quality params
    r_empty_conv = sr.convertSlices(raw_png, [], format='webp', width=12, height=15, quality=85)
    assert r_empty_conv is not None and r_empty_conv['errorCode'] == 'ok'
    assert r_empty_conv['format'] == 'webp'
    assert (r_empty_conv['outWidth'], r_empty_conv['outHeight']) == (12, 15)

    # 3. Format conversion + post-slice resize
    r_conv = sr.convertSlices(raw_png, [2, 0, 1], format='webp', width=12, height=15)
    assert r_conv['errorCode'] == 'ok' and r_conv['format'] == 'webp'
    assert (r_conv['outWidth'], r_conv['outHeight']) == (12, 15)

    # 4. JPEG roundtrip keeps jpg format and rearranges slices accurately
    jpg_im = Image.new('RGB', (40, 103))
    jpx = jpg_im.load()
    for y in range(103):
        val = (240, 10, 10) if y >= 90 else (10, 10, 240)
        for x in range(40):
            jpx[x, y] = val
    jbuf = io.BytesIO()
    jpg_im.save(jbuf, format='JPEG', quality=98)
    raw_jpg = jbuf.getvalue()
    r_jpg = sr.convertSlices(raw_jpg, 10)
    assert r_jpg['errorCode'] == 'ok' and r_jpg['format'] == 'jpg'
    dec_jpg = Image.open(io.BytesIO(r_jpg['data']))
    top_r, _, top_b = dec_jpg.getpixel((20, 4))
    bot_r, _, bot_b = dec_jpg.getpixel((20, 98))
    assert top_r > 200 and top_b < 50, f'Expected red at top, got {(top_r, top_b)}'
    assert bot_b > 200 and bot_r < 50, f'Expected blue at bottom, got {(bot_r, bot_b)}'

    # 5. Error contracts
    assert sr.convertSlices(b'', 10) is None
    assert sr.convertSlices(raw_png, True) is None
    assert sr.convertSlices(raw_png, '') is None
    assert sr.convertSlices(raw_png, '012') is None
    assert sr.convertSlices(raw_png, b'') is None
    assert sr.convertSlices(raw_png, [1, 3, 2])['errorCode'] == 'invalid_arg'
    assert sr.convertSlices(raw_png, [0, 0, 1])['errorCode'] == 'invalid_arg'
    assert sr.convertSlices(raw_png, [-1, 0])['errorCode'] == 'invalid_arg'
    assert sr.convertSlices(raw_png, [1, 0], axis='z')['errorCode'] == 'invalid_arg'
    r_cs_gif = sr.convertSlices(raw_png, 10, format='gif')
    assert r_cs_gif['errorCode'] == 'ok' and r_cs_gif['format'] == 'gif' and r_cs_gif['data']
    assert sr.convertSlices(raw_png, 10, format='xyz')['errorCode'] == 'invalid_arg'
    assert sr.convertSlices(b'not an image', 1)['errorCode'] == 'unsupported'

    # 6. Multi-threaded concurrency safety
    def worker(idx):
        order = [2, 0, 1] if (idx % 2 == 0) else 7
        axis = 'x' if (idx % 3 == 0) else 'y'
        out = sr.convertSlices(raw_png, order, axis=axis)
        return out is not None and out['errorCode'] == 'ok'

    with ThreadPoolExecutor(max_workers=8) as ex:
        assert all(ex.map(worker, range(64)))

    # 7. Global sweet-spot defaults & per-call quality override (must not rely on or mutate global quality)
    noisy = Image.effect_noise((128, 128), 64).convert('RGB')
    nbuf = io.BytesIO()
    noisy.save(nbuf, format='PNG')
    noisy_png = nbuf.getvalue()

    # Verify default global quality values match sweet-spot presets:
    # webp=80, jpeg=85, jxl=90, gif=90, avif=75
    assert sr.convert(noisy_png, 'webp')['data'] == sr.convert(noisy_png, 'webp', quality=80)['data']
    assert sr.convert(noisy_png, 'jpg')['data'] == sr.convert(noisy_png, 'jpg', quality=85)['data']
    assert sr.convert(noisy_png, 'jxl')['data'] == sr.convert(noisy_png, 'jxl', quality=90)['data']
    assert sr.convert(noisy_png, 'gif')['data'] == sr.convert(noisy_png, 'gif', quality=90)['data']
    if getattr(sr, 'HAS_AVIF_ENCODE', False):
        assert sr.convert(noisy_png, 'avif')['data'] == sr.convert(noisy_png, 'avif', quality=75)['data']

    # Verify new global quality setters (range validation + effect)
    for setter in (sr.setJpegQuality, sr.setJxlQuality, sr.setGifQuality):
        assert setter(0) == -1
        assert setter(101) == -1
    assert sr.setJpegQuality(30) == 0
    assert sr.convert(noisy_png, 'jpg')['data'] == sr.convert(noisy_png, 'jpg', quality=30)['data']
    assert sr.setJpegQuality(85) == 0
    assert sr.setJxlQuality(50) == 0
    assert sr.convert(noisy_png, 'jxl')['data'] == sr.convert(noisy_png, 'jxl', quality=50)['data']
    assert sr.setJxlQuality(90) == 0
    assert sr.setGifQuality(30) == 0
    assert sr.convert(noisy_png, 'gif')['data'] == sr.convert(noisy_png, 'gif', quality=30)['data']
    assert sr.setGifQuality(90) == 0

    # Global webp=100 (lossless), per-call quality=25 must produce much smaller lossy webp
    sr.setWebpQuality(100)
    w_global = sr.convert(noisy_png, 'webp')
    w_low = sr.convert(noisy_png, 'webp', quality=25)
    w_after = sr.convert(noisy_png, 'webp')
    assert w_global['errorCode'] == 'ok' and w_low['errorCode'] == 'ok' and w_after['errorCode'] == 'ok'
    assert len(w_low['data']) < len(w_global['data'])
    assert len(w_after['data']) == len(w_global['data'])
    sr.setWebpQuality(80)

    # JPEG per-call quality
    j_low = sr.convert(noisy_png, 'jpg', quality=20)
    j_hi = sr.convert(noisy_png, 'jpg', quality=95)
    assert j_low['errorCode'] == 'ok' and j_hi['errorCode'] == 'ok'
    assert len(j_low['data']) < len(j_hi['data'])

    # JXL per-call quality (lossy vs lossless 100)
    x_low = sr.convert(noisy_png, 'jxl', quality=40)
    x_ll = sr.convert(noisy_png, 'jxl', quality=100)
    assert x_low['errorCode'] == 'ok' and x_ll['errorCode'] == 'ok'
    assert len(x_low['data']) < len(x_ll['data'])
    assert sr.decodeRaw(x_ll['data'], pixelFormat='rgb')['data'] == noisy.tobytes()

    # AVIF per-call quality (if enabled)
    if getattr(sr, 'HAS_AVIF_ENCODE', False):
        sr.setAvifQuality(80)
        a_low = sr.convert(noisy_png, 'avif', quality=20)
        a_ll = sr.convert(noisy_png, 'avif', quality=100)
        assert a_low['errorCode'] == 'ok' and a_ll['errorCode'] == 'ok'
        assert len(a_low['data']) < len(a_ll['data'])
        assert sr.decodeRaw(a_ll['data'], pixelFormat='rgb')['data'] == noisy.tobytes()

    # convertSlices per-call quality (including identity slices re-encode when quality is set)
    cs_low = sr.convertSlices(noisy_png, [1, 0], format='jpg', quality=25)
    cs_hi = sr.convertSlices(noisy_png, [1, 0], format='jpg', quality=95)
    assert cs_low['errorCode'] == 'ok' and cs_hi['errorCode'] == 'ok'
    assert len(cs_low['data']) < len(cs_hi['data'])
    cs_id_q = sr.convertSlices(j_hi['data'], 1, quality=20)
    assert cs_id_q['errorCode'] == 'ok' and len(cs_id_q['data']) < len(j_hi['data'])

    # Invalid quality handling
    assert sr.convert(noisy_png, 'jpg', quality=0)['errorCode'] == 'invalid_arg'
    assert sr.convert(noisy_png, 'jpg', quality=101)['errorCode'] == 'invalid_arg'
    assert sr.convert(noisy_png, 'jpg', quality=-5)['errorCode'] == 'invalid_arg'
    assert sr.convert(noisy_png, 'jpg', quality=True) is None
    assert sr.convert(noisy_png, 'jpg', quality='80') is None
    assert sr.convertSlices(noisy_png, 2, format='jpg', quality=0)['errorCode'] == 'invalid_arg'
    assert sr.convertSlices(noisy_png, 2, format='jpg', quality=False) is None

    return {'parity_cases': len(cases), 'concurrent_ops': 64, 'quality_checked': True}


def _test_gif_encode(sr, directory):
    bufs = _make_base_samples(sr)

    # 1. Static RGBA PNG -> GIF preserves format, dimensions, and transparency
    r_static = sr.convert(bufs['png'], 'gif')
    assert r_static['errorCode'] == 'ok' and r_static['format'] == 'gif' and r_static['data']
    pr_static = sr.probe(r_static['data'])
    assert pr_static['format'] == 'gif' and pr_static['width'] == 48 and pr_static['height'] == 24
    assert pr_static['isAnimated'] is False and pr_static['frameCount'] == 1 and pr_static['loopCount'] == 1

    # 2. Input GIF with format='' keeps original format 'gif'
    r_keep = sr.convert(bufs['gif_ani'], '')
    assert r_keep['errorCode'] == 'ok' and r_keep['format'] == 'gif' and r_keep['inFormat'] == 'gif'
    assert r_keep['isAnimated'] is True and r_keep['data']
    pr_keep = sr.probe(r_keep['data'])
    assert pr_keep['format'] == 'gif' and pr_keep['frameCount'] == 3 and pr_keep['loopCount'] == 3

    # Verify delays and pixels via both AnimDecoder and Pillow
    dec = sr.AnimDecoder(r_keep['data'], pixelFormat='rgba')
    assert dec.errorCode == 'ok' and dec.frameCount == 3 and dec.loopCount == 3
    got_delays = []
    got_centers = []
    for _ in range(3):
        fr = dec.nextFrame()
        assert fr is not None
        got_delays.append(fr['durationMs'])
        off = (12 * 48 + 24) * 4
        got_centers.append(tuple(fr['data'][off:off + 3]))
    dec.close()
    assert got_delays == [50, 80, 110], f'Unexpected GIF delays: {got_delays}'
    assert got_centers[0][0] > 200 and got_centers[0][1] < 50
    assert got_centers[1][1] > 200 and got_centers[1][0] < 50
    assert got_centers[2][2] > 200 and got_centers[2][0] < 50

    with Image.open(io.BytesIO(r_keep['data'])) as pil_im:
        assert pil_im.format == 'GIF' and getattr(pil_im, 'n_frames', 1) == 3

    # 3. Animated transparent APNG with opaque->transparent pixel transition (Disposal=2 path)
    tf0 = Image.new('RGBA', (32, 32), (0, 0, 0, 0))
    for y in range(4, 20):
        for x in range(4, 20):
            tf0.putpixel((x, y), (240, 30, 30, 255))
    tf1 = Image.new('RGBA', (32, 32), (0, 0, 0, 0))
    for y in range(14, 28):
        for x in range(14, 28):
            tf1.putpixel((x, y), (30, 60, 240, 255))
    apng_buf = io.BytesIO()
    tf0.save(apng_buf, format='PNG', save_all=True, append_images=[tf1], duration=[60, 90], loop=0, disposal=2)
    r_trans = sr.convert(apng_buf.getvalue(), 'gif')
    assert r_trans['errorCode'] == 'ok' and r_trans['format'] == 'gif' and r_trans['isAnimated'] is True
    pr_trans = sr.probe(r_trans['data'])
    assert pr_trans['frameCount'] == 2 and pr_trans['loopCount'] == 0

    # Check both AnimDecoder and Pillow see pixel (6,6) turn transparent in frame 1 (no ghosting)
    dec_t = sr.AnimDecoder(r_trans['data'], pixelFormat='rgba')
    f0_t = dec_t.nextFrame()
    f1_t = dec_t.nextFrame()
    dec_t.close()
    p6_off = (6 * 32 + 6) * 4
    p22_off = (22 * 32 + 22) * 4
    assert f0_t['data'][p6_off + 3] == 255 and f0_t['data'][p6_off] > 200
    assert f1_t['data'][p6_off + 3] == 0, f'Expected transparent at (6,6) in frame 1, got alpha={f1_t["data"][p6_off + 3]}'
    assert f1_t['data'][p22_off + 3] == 255 and f1_t['data'][p22_off + 2] > 200

    with Image.open(io.BytesIO(r_trans['data'])) as pil_t:
        assert getattr(pil_t, 'n_frames', 1) == 2
        pil_t.seek(0)
        p0 = pil_t.convert('RGBA')
        assert p0.getpixel((6, 6))[3] == 255 and p0.getpixel((6, 6))[0] > 200
        pil_t.seek(1)
        p1 = pil_t.convert('RGBA')
        assert p1.getpixel((6, 6))[3] == 0, f'Pillow expected transparent at (6,6) in frame 1, got {p1.getpixel((6, 6))}'
        assert p1.getpixel((22, 22))[3] == 255 and p1.getpixel((22, 22))[2] > 200

    # 4. Loop count = 1 (play once) omits NETSCAPE2.0 and probes back as 1
    once_buf = io.BytesIO()
    tf0.save(once_buf, format='PNG', save_all=True, append_images=[tf1], duration=[70, 70], loop=1, disposal=2)
    r_once = sr.convert(once_buf.getvalue(), 'gif')
    assert r_once['errorCode'] == 'ok' and sr.probe(r_once['data'])['loopCount'] == 1

    # 5. Per-call quality override affects palette/size on noisy image
    noisy = Image.effect_noise((128, 128), 64).convert('RGB')
    nbuf = io.BytesIO()
    noisy.save(nbuf, format='PNG')
    noisy_png = nbuf.getvalue()
    g_low = sr.convert(noisy_png, 'gif', quality=20)
    g_hi = sr.convert(noisy_png, 'gif', quality=95)
    assert g_low['errorCode'] == 'ok' and g_hi['errorCode'] == 'ok'
    assert len(g_low['data']) < len(g_hi['data'])

    # 6. Multi-threaded concurrency safety for ExoQuant + GIF LZW encoder
    def gif_worker(idx):
        src = bufs['gif_ani'] if (idx % 2 == 0) else noisy_png
        q = 90 if (idx % 3 == 0) else 45
        res = sr.convert(src, 'gif', quality=q)
        return res is not None and res['errorCode'] == 'ok' and res['format'] == 'gif' and len(res['data']) > 14

    with ThreadPoolExecutor(max_workers=8) as ex:
        assert all(ex.map(gif_worker, range(32)))

    return {
        'static_bytes': len(r_static['data']),
        'anim_bytes': len(r_keep['data']),
        'trans_anim_bytes': len(r_trans['data']),
        'quality_low_bytes': len(g_low['data']),
        'quality_high_bytes': len(g_hi['data']),
        'concurrent_ops': 32,
    }


def _make_minimal_psd_rgb(width, height, rgb):
    """Build a minimal valid 8-bit RGB uncompressed composite PSD in memory."""
    r, g, b = rgb
    plane_sz = width * height
    header = struct.pack('>4sH6sHIIHH', b'8BPS', 1, b'\x00' * 6, 3, height, width, 8, 3)
    color_mode_data = struct.pack('>I', 0)
    image_resources = struct.pack('>I', 0)
    layer_mask_info = struct.pack('>I', 0)
    comp = struct.pack('>H', 0)  # Raw uncompressed
    image_data = bytes([r]) * plane_sz + bytes([g]) * plane_sz + bytes([b]) * plane_sz
    return header + color_mode_data + image_resources + layer_mask_info + comp + image_data


def _make_minimal_dib_ico(width, height, rgba, is_cur=False):
    """Build a minimal 32-bit DIB ICO or CUR file with XOR + AND mask."""
    r, g, b, a = rgba
    xor_row = bytes([b, g, r, a]) * width
    xor_data = xor_row * height
    and_stride = ((width + 31) // 32) * 4
    and_data = bytes(and_stride * height)
    bih = struct.pack('<IiiHHIIiiII', 40, width, height * 2, 1, 32, 0, len(xor_data), 0, 0, 0, 0)
    payload = bih + xor_data + and_data
    ico_type = 2 if is_cur else 1
    hdr = struct.pack('<HHH', 0, ico_type, 1)
    entry = struct.pack(
        '<BBBBHHII',
        0 if width == 256 else width,
        0 if height == 256 else height,
        0,
        0,
        1 if not is_cur else 0,
        32 if not is_cur else 0,
        len(payload),
        22,
    )
    return hdr + entry + payload


def _test_extended_formats(sr, directory):
    bufs = _make_base_samples(sr)

    # 1. TIFF: 8-bit RGBA & 16-bit RGB round-trip + EXIF orientation
    c_tiff = sr.convert(bufs['png'], 'tiff')
    assert c_tiff['errorCode'] == 'ok' and c_tiff['format'] == 'tiff' and c_tiff['bitDepth'] == 8
    p_tiff = sr.probe(c_tiff['data'])
    assert (p_tiff['errorCode'], p_tiff['format'], p_tiff['width'], p_tiff['height'], p_tiff['hasAlpha'], p_tiff['bitDepth']) == ('ok', 'tiff', 48, 24, True, 8)
    r_tiff = sr.decodeRaw(c_tiff['data'], pixelFormat='rgba')
    assert r_tiff['errorCode'] == 'ok' and list(r_tiff['data'][:4]) == [200, 100, 50, 128]

    # 16-bit low-bit fidelity check (non-8bit-replicated samples) across PNM -> PNG -> TIFF -> JP2
    p6_hi16 = b'P6\n2 1\n65535\n' + struct.pack('>HHHHHH', 0x1234, 0x5678, 0x9ABC, 0xFEDC, 0x0102, 0x7789)
    png16_hi = sr.convert(p6_hi16, 'png')
    assert png16_hi['errorCode'] == 'ok' and png16_hi['bitDepth'] == 16
    tiff16_hi = sr.convert(png16_hi['data'], 'tiff')
    assert tiff16_hi['errorCode'] == 'ok' and tiff16_hi['bitDepth'] == 16
    r_tiff16_hi = sr.decodeRaw(tiff16_hi['data'], pixelFormat='rgb', bitDepth=16)
    assert r_tiff16_hi['errorCode'] == 'ok' and r_tiff16_hi['outBitDepth'] == 16
    assert struct.unpack('<HHHHHH', r_tiff16_hi['data'][:12]) == (0x1234, 0x5678, 0x9ABC, 0xFEDC, 0x0102, 0x7789)

    jp2_16_hi = sr.convert(png16_hi['data'], 'jp2')
    assert jp2_16_hi['errorCode'] == 'ok' and jp2_16_hi['bitDepth'] == 16
    r_jp2_16_hi = sr.decodeRaw(jp2_16_hi['data'], pixelFormat='rgb', bitDepth=16)
    assert r_jp2_16_hi['errorCode'] == 'ok' and r_jp2_16_hi['outBitDepth'] == 16
    assert struct.unpack('<HHHHHH', r_jp2_16_hi['data'][:12]) == (0x1234, 0x5678, 0x9ABC, 0xFEDC, 0x0102, 0x7789)

    # 16-bit TIFF round-trip from 16-bit PNG
    png16 = sr.convert(bufs['avif_ani12'], 'png')
    assert png16['errorCode'] == 'ok' and png16['bitDepth'] == 16
    c_tiff16 = sr.convert(png16['data'], 'tif')
    assert c_tiff16['errorCode'] == 'ok' and c_tiff16['bitDepth'] == 16
    p_tiff16 = sr.probe(c_tiff16['data'])
    assert p_tiff16['errorCode'] == 'ok' and p_tiff16['format'] == 'tiff' and p_tiff16['bitDepth'] == 16
    r_tiff16 = sr.decodeRaw(c_tiff16['data'], pixelFormat='rgb', bitDepth=0)
    assert r_tiff16['errorCode'] == 'ok' and r_tiff16['bitDepth'] == 16 and r_tiff16['outBitDepth'] == 16

    # TIFF EXIF orientation 6 (90 deg CW -> width/height swapped)
    im_orient = Image.new('RGB', (40, 20), (10, 200, 30))
    bio_orient = io.BytesIO()
    im_orient.save(bio_orient, format='TIFF', tiffinfo={274: 6})
    p_ori_auto = sr.probe(bio_orient.getvalue(), autoTransform=True)
    p_ori_raw = sr.probe(bio_orient.getvalue(), autoTransform=False)
    assert (p_ori_auto['width'], p_ori_auto['height'], p_ori_auto['orientation']) == (20, 40, 6)
    assert (p_ori_raw['width'], p_ori_raw['height']) == (40, 20)
    r_ori_auto = sr.decodeRaw(bio_orient.getvalue(), autoTransform=True, pixelFormat='rgb')
    assert (r_ori_auto['width'], r_ori_auto['height']) == (20, 40)

    # 2. JPEG 2000 (JP2 & J2K): 8-bit RGBA & 16-bit round-trip
    c_jp2 = sr.convert(bufs['png'], 'jp2')
    assert c_jp2['errorCode'] == 'ok' and c_jp2['format'] == 'jp2'
    p_jp2 = sr.probe(c_jp2['data'])
    assert (p_jp2['errorCode'], p_jp2['format'], p_jp2['width'], p_jp2['height'], p_jp2['hasAlpha']) == ('ok', 'jp2', 48, 24, True)
    r_jp2 = sr.decodeRaw(c_jp2['data'], pixelFormat='rgba')
    assert r_jp2['errorCode'] == 'ok' and list(r_jp2['data'][:4]) == [200, 100, 50, 128]

    c_j2k = sr.convert(bufs['jpg'], 'j2k')
    assert c_j2k['errorCode'] == 'ok' and c_j2k['format'] == 'j2k'
    p_j2k = sr.probe(c_j2k['data'])
    assert (p_j2k['errorCode'], p_j2k['format'], p_j2k['width'], p_j2k['height']) == ('ok', 'j2k', 48, 24)

    c_jp2_16 = sr.convert(png16['data'], 'jp2')
    assert c_jp2_16['errorCode'] == 'ok' and c_jp2_16['bitDepth'] == 16
    assert sr.probe(c_jp2_16['data'])['bitDepth'] == 16

    # 3. ICO & CUR: PNG-in-ICO round-trip + DIB ICO/CUR decode + size cap
    c_ico = sr.convert(bufs['png'], 'ico')
    assert c_ico['errorCode'] == 'ok' and c_ico['format'] == 'ico'
    p_ico = sr.probe(c_ico['data'])
    assert (p_ico['errorCode'], p_ico['format'], p_ico['width'], p_ico['height']) == ('ok', 'ico', 48, 24)
    r_ico = sr.decodeRaw(c_ico['data'], pixelFormat='rgba')
    assert r_ico['errorCode'] == 'ok' and list(r_ico['data'][:4]) == [200, 100, 50, 128]

    dib_ico = _make_minimal_dib_ico(16, 16, (10, 20, 30, 200), is_cur=False)
    assert sr.probe(dib_ico)['format'] == 'ico'
    r_dib_ico = sr.decodeRaw(dib_ico, pixelFormat='rgba')
    assert r_dib_ico['errorCode'] == 'ok' and list(r_dib_ico['data'][:4]) == [10, 20, 30, 200]

    dib_cur = _make_minimal_dib_ico(16, 16, (40, 50, 60, 255), is_cur=True)
    assert sr.probe(dib_cur)['format'] == 'cur'
    c_cur_fb = sr.convert(dib_cur, '')
    assert c_cur_fb['errorCode'] == 'ok' and c_cur_fb['format'] == 'png'

    big_ico = sr.convert(bufs['png'], 'ico', width=300, height=300)
    assert big_ico['data'] is None and big_ico['errorCode'] == 'invalid_arg'

    # 4. TGA: encode/decode round-trip + Pillow RLE TGA + anti-false-positive check
    c_tga = sr.convert(bufs['png'], 'tga')
    assert c_tga['errorCode'] == 'ok' and c_tga['format'] == 'tga'
    p_tga = sr.probe(c_tga['data'])
    assert (p_tga['errorCode'], p_tga['format'], p_tga['width'], p_tga['height'], p_tga['hasAlpha']) == ('ok', 'tga', 48, 24, True)
    r_tga = sr.decodeRaw(c_tga['data'], pixelFormat='rgba')
    assert r_tga['errorCode'] == 'ok' and list(r_tga['data'][:4]) == [200, 100, 50, 128]

    bio_rle = io.BytesIO()
    Image.new('RGB', (32, 16), (90, 180, 45)).save(bio_rle, format='TGA', compression='tga_rle')
    r_tga_rle = sr.decodeRaw(bio_rle.getvalue(), pixelFormat='rgb')
    assert r_tga_rle['errorCode'] == 'ok' and list(r_tga_rle['data'][:3]) == [90, 180, 45]
    assert sr.probe(b'\x00\x00\x02' + b'\x00' * 20)['errorCode'] == 'unsupported'

    # N6: TGA all 4 origin flags (0x00, 0x10 right-to-left, 0x20 top-to-bottom, 0x30 top-right)
    for flag in (0x00, 0x10, 0x20, 0x30):
        tga_hdr = bytes([0, 0, 2]) + bytes(9) + bytes([2, 0, 2, 0, 24, flag])
        # 4 distinct corners in BGR order
        tga_pix = bytes([0, 0, 255,  0, 255, 0,  255, 0, 0,  0, 255, 255])
        tga_raw = tga_hdr + tga_pix
        ref_rgb = Image.open(io.BytesIO(tga_raw)).convert('RGB').tobytes()
        r_tga_ori = sr.decodeRaw(tga_raw, pixelFormat='rgb')
        assert r_tga_ori['errorCode'] == 'ok' and r_tga_ori['data'] == ref_rgb, f'TGA origin flag {flag:#x} mismatch'
        c_tga_png = sr.convert(tga_raw, 'png')
        assert c_tga_png['errorCode'] == 'ok'
        assert Image.open(io.BytesIO(c_tga_png['data'])).convert('RGB').tobytes() == ref_rgb

    # N3: ICC profile preservation on TIFF and JP2 encode
    try:
        from PIL import ImageCms
        srgb_icc = ImageCms.ImageCmsProfile(ImageCms.createProfile('sRGB')).tobytes()
        bio_icc = io.BytesIO()
        Image.new('RGB', (32, 24), (120, 34, 63)).save(bio_icc, 'PNG', icc_profile=srgb_icc)
        c_tiff_icc = sr.convert(bio_icc.getvalue(), 'tiff')
        assert c_tiff_icc['errorCode'] == 'ok' and c_tiff_icc['data']
        with Image.open(io.BytesIO(c_tiff_icc['data'])) as icc_im:
            assert icc_im.info.get('icc_profile') == srgb_icc, 'ICC lost for tiff'

        c_jp2_icc = sr.convert(bio_icc.getvalue(), 'jp2')
        assert c_jp2_icc['errorCode'] == 'ok' and c_jp2_icc['data']
        jp2_bytes = c_jp2_icc['data']
        # Verify ISO 15444-1 colr box (METH=2 + exact ICC bytes) and round-trip via PNG
        colr_pos = jp2_bytes.find(b'colr')
        assert colr_pos >= 4, 'JP2 missing colr box'
        colr_len = struct.unpack('>I', jp2_bytes[colr_pos - 4:colr_pos])[0]
        assert jp2_bytes[colr_pos + 4] == 2, 'JP2 colr METH != 2 (ICC)'
        assert jp2_bytes[colr_pos + 7:colr_pos - 4 + colr_len] == srgb_icc, 'JP2 colr ICC bytes mismatch'
        c_jp2_rt = sr.convert(jp2_bytes, 'png')
        assert c_jp2_rt['errorCode'] == 'ok'
        with Image.open(io.BytesIO(c_jp2_rt['data'])) as rt_im:
            assert rt_im.info.get('icc_profile') == srgb_icc, 'JP2 -> PNG ICC roundtrip mismatch'
    except ImportError:
        pass

    # N7: WebP animation loopCount clamps large finite counts to 65535 instead of 0 (infinite)
    for req_loop, exp_webp in ((0, 0), (1, 1), (65535, 65535), (65536, 65535), (70000, 65535)):
        bio_apng = io.BytesIO()
        fa = Image.new('RGB', (16, 16), (200, 40, 40))
        fb = Image.new('RGB', (16, 16), (40, 180, 40))
        fa.save(bio_apng, 'PNG', save_all=True, append_images=[fb], loop=req_loop, duration=100)
        c_webp_loop = sr.convert(bio_apng.getvalue(), 'webp')
        assert c_webp_loop['errorCode'] == 'ok'
        assert sr.probe(c_webp_loop['data'])['loopCount'] == exp_webp, f'WebP loopCount mismatch for {req_loop}'

    # 5. PNM (P3 ASCII, P5/P6 binary 8-bit & 16-bit)
    p3_bytes = b'P3\n# comment\n2 2\n255\n10 20 30  40 50 60\n70 80 90  100 110 120\n'
    p_p3 = sr.probe(p3_bytes)
    assert (p_p3['errorCode'], p_p3['format'], p_p3['width'], p_p3['height']) == ('ok', 'pnm', 2, 2)
    r_p3 = sr.decodeRaw(p3_bytes, pixelFormat='rgb')
    assert r_p3['errorCode'] == 'ok' and list(r_p3['data'][:6]) == [10, 20, 30, 40, 50, 60]

    p6_16 = b'P6\n2 1\n65535\n' + struct.pack('>HHHHHH', 65535, 32768, 0, 1000, 2000, 3000)
    p_p6 = sr.probe(p6_16)
    assert (p_p6['errorCode'], p_p6['format'], p_p6['bitDepth']) == ('ok', 'pnm', 16)
    c_pnm_fb = sr.convert(p6_16, '')
    assert c_pnm_fb['errorCode'] == 'ok' and c_pnm_fb['format'] == 'png' and c_pnm_fb['bitDepth'] == 16
    assert sr.convert(bufs['png'], 'pnm')['errorCode'] == 'unsupported'

    # 6. PSD (composite 8-bit RGB + unsupported save)
    psd_bytes = _make_minimal_psd_rgb(16, 12, (77, 133, 211))
    p_psd = sr.probe(psd_bytes)
    assert (p_psd['errorCode'], p_psd['format'], p_psd['width'], p_psd['height']) == ('ok', 'psd', 16, 12)
    r_psd = sr.decodeRaw(psd_bytes, pixelFormat='rgb')
    assert r_psd['errorCode'] == 'ok' and list(r_psd['data'][:3]) == [77, 133, 211]
    c_psd_fb = sr.convert(psd_bytes, '')
    assert c_psd_fb['errorCode'] == 'ok' and c_psd_fb['format'] == 'png'
    assert sr.convert(bufs['png'], 'psd')['errorCode'] == 'unsupported'

    # 7. HEIF plugin API & read-only save guard
    assert isinstance(sr.hasHeifPlugin(), bool)
    assert isinstance(sr.getHeifVersion(), str)
    assert sr.convert(bufs['png'], 'heic')['errorCode'] == 'unsupported'
    assert sr.convert(bufs['png'], 'heif')['errorCode'] == 'unsupported'

    return {
        'tiff_bytes': len(c_tiff['data']),
        'tiff16_bytes': len(c_tiff16['data']),
        'jp2_bytes': len(c_jp2['data']),
        'ico_bytes': len(c_ico['data']),
        'tga_bytes': len(c_tga['data']),
        'has_heif_plugin': sr.hasHeifPlugin(),
    }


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
    'codec_convert_slices': _test_convert_slices,
    'codec_gif_encode': _test_gif_encode,
    'codec_extended_formats': _test_extended_formats,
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
