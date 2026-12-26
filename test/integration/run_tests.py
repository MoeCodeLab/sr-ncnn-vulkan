"""Source-derived image tests, persistent visual reports and isolated native workers."""
import argparse
from concurrent.futures import ThreadPoolExecutor, as_completed
from datetime import datetime
import hashlib
import io
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time
import traceback
from uuid import uuid4

FORMATS = ('png', 'jpg', 'webp', 'bmp', 'apng', 'jxl', 'avif', 'gif')
BASE_MODEL = 'MODEL_WAIFU2X_CUNET_UP2X_DENOISE3X'


def default_models_dir():
    here = Path(__file__).resolve()
    for candidate in (here.parent.parent.parent / 'models', here.parent.parent / 'models'):
        if candidate.is_dir():
            return str(candidate)
    return None


def model_files(root, name, model_list=None):
    base = name.removeprefix('MODEL_').removesuffix('_TTA')
    if model_list is not None:
        for entry in model_list:
            if entry.get('name') == base:
                file_name = entry.get('fileName') or ''
                if not file_name:
                    return []
                model_dir = entry.get('modelDir') or ''
                folder = Path(root) / model_dir if model_dir else Path(root)
                return [folder / (file_name + ext) for ext in ('.param', '.bin')]
    return [Path(root) / base.split('_', 1)[0].lower() / (base + ext) for ext in ('.param', '.bin')]


def make_cases(suite, names, has_avif_encode=False):
    cases = []
    if suite in ('all', 'codec'):
        import codec_cases
        cases += codec_cases.make_codec_cases()
    if suite in ('all', 'convert'):
        src_formats = ('jpg', 'png', 'bmp', 'jxl', 'webp', 'apng', 'gif', 'avif')
        dst_formats = ('jpg', 'png', 'bmp', 'jxl', 'webp', 'apng', 'gif') + (('avif',) if has_avif_encode else ())
        cases += [dict(name='convert_{}_to_{}'.format(src, dst), suite='convert', format=src, target=dst)
                  for src in src_formats for dst in dst_formats]
        cases += [dict(name='convert_animation_{}_to_{}'.format(src, dst), suite='convert',
                       format=src, target=dst, animation=True)
                  for src in ('gif', 'apng', 'avif') for dst in ('jpg', 'png', 'bmp', 'webp', 'apng', 'gif')]
        cases.append(dict(name='convert_animation_gif_to_jxl', suite='convert',
                          format='gif', target='jxl', animation=True))
        cases.append(dict(name='convert_animation_avif_to_jxl', suite='convert',
                          format='avif', target='jxl', animation=True))
        if has_avif_encode:
            cases.append(dict(name='convert_animation_gif_to_avif', suite='convert',
                              format='gif', target='avif', animation=True))
            cases.append(dict(name='convert_animation_avif_to_avif', suite='convert',
                              format='avif', target='avif', animation=True))
    if suite in ('all', 'formats'):
        cases += [dict(name='format_' + fmt, suite='formats', format=fmt, model=BASE_MODEL) for fmt in FORMATS]
        cases.append(dict(name='format_avif_animated', suite='formats', format='avif', animation=True, model=BASE_MODEL))
    if suite in ('all', 'bitdepth'):
        import fixtures
        cases += [dict(name='depth_' + v['format'] + '_' + v['variant'], suite='bitdepth', model=BASE_MODEL, **v)
                  for v in fixtures.bitdepth_variants()]
    if suite in ('all', 'orientation'):
        for fmt in ('png', 'jpg', 'webp', 'jxl', 'avif'):
            for orientation in range(1, 9):
                for auto in (True, False):
                    cases.append(dict(name='orientation_{}_{}_{}'.format(fmt, orientation, 'on' if auto else 'off'),
                                      suite='orientation', format=fmt, orientation=orientation, auto=auto, model=BASE_MODEL))
    if suite in ('all', 'models'):
        for name in names:
            case = dict(name='model_' + name, suite='models', format='png', model=name)
            if name.startswith('MODEL_MANGAJANAI_'):
                case['variant'] = 'gray8'
            cases.append(case)
    return cases


def worker(case, options, directory):
    if case['suite'] == 'codec':
        import codec_cases
        codec_cases.run_codec_case(case, directory)
        return
    import fixtures
    from PIL import Image
    from sr_vulkan import sr_vulkan as sr
    prepared = json.loads((directory / 'prepared.json').read_text(encoding='utf-8'))
    if case['suite'] == 'convert':
        res = sr.convert((directory / prepared['input']).read_bytes(), case['target'])
        if isinstance(res, dict):
            logged_res = {k: ('<bytes:{}>'.format(len(v)) if isinstance(v, (bytes, bytearray, memoryview)) else v)
                          for k, v in res.items()}
        else:
            logged_res = res
        print('convert_result=' + json.dumps({
            'target': case['target'],
            'result': logged_res,
            'lastError': sr.getLastError() if hasattr(sr, 'getLastError') else '',
        }, ensure_ascii=False, default=str), flush=True)
        if res is None:
            raise AssertionError('convert returned None: ' + sr.getLastError())
        assert isinstance(res, dict), 'convert returned non-dict: {!r}'.format(type(res).__name__)
        assert res.get('errorCode', 'ok') == 'ok', 'convert errorCode={!r}: {}'.format(
            res.get('errorCode'), res.get('error'))
        output = res.get('data')
        err_msg = res.get('error') or (sr.getLastError() if hasattr(sr, 'getLastError') else '')
        assert isinstance(output, bytes) and output, 'convert returned empty or invalid bytes: ' + err_msg
        target = case['target']
        returned_fmt = str(res.get('format', '')).lower()
        assert returned_fmt in ({'jpg', 'jpeg'} if target == 'jpg' else {target}), 'Wrong returned format: ' + returned_fmt
        (directory / ('output.' + target)).write_bytes(output)
        actual = fixtures.detect_format(output)
        assert actual == target, 'Wrong converted container: {} expected {}'.format(actual, target)
        # Independently decode pixels without applying output EXIF.
        if target == 'jxl':
            frames = fixtures._decode_jxl_frames(output)
        else:
            frames = []
            with Image.open(io.BytesIO(output)) as image:
                for index in range(getattr(image, 'n_frames', 1)):
                    image.seek(index)
                    frames.append(image.convert('RGB'))
        assert len(frames) == len(prepared['references']), 'Wrong converted frame count'
        metrics = []
        for index, (frame, reference) in enumerate(zip(frames, prepared['references'])):
            frame.save(directory / ('output_{}.png'.format(index)))
            metrics.append(fixtures.assert_reference(frame, directory / reference, scale=1))
        details = dict(metrics=metrics, output_format=target, output_size=list(frames[0].size))
        (directory / 'worker.json').write_text(json.dumps(details, indent=2), encoding='utf-8')
        return
    if options.models:
        model_list = sr.getModelList() if hasattr(sr, 'getModelList') else None
        missing = [str(p) for p in model_files(options.models, case['model'], model_list) if not p.is_file()]
        assert not missing, 'Missing model files: ' + ', '.join(missing)
    if case.get('auto') is False:
        assert hasattr(sr, 'setAutoTransform'), 'Loaded extension has no setAutoTransform: ' + sr.__file__
    initialized = False
    try:
        status = sr.init()
        initialized = True
        infos = sr.getGpuInfo()
        device = options.device
        if device == 'auto':
            device = 'cpu' if status < 0 or not infos or (len(infos) == 1 and 'LLVM' in infos[0]) else 'gpu'
        if device == 'gpu':
            assert status >= 0 and infos and 0 <= options.gpu < len(infos), 'Requested GPU unavailable'
        if options.models:
            assert sr.setModelPath(options.models) == 0
        threads = options.threads or (1 if options.jobs > 1 else min(4, os.cpu_count() or 1))
        code = sr.initSet(-1, threads) if device == 'cpu' else sr.initSet(options.gpu)
        assert code == 0, 'initSet failed: {} {}'.format(code, sr.getLastError())
        if case['suite'] == 'orientation' and hasattr(sr, 'setAutoTransform'):
            assert sr.setAutoTransform(case['auto']) == 0
        print('extension={} device={} threads={} GPUs={}'.format(sr.__file__, device, threads, infos), flush=True)
        data = (directory / prepared['input']).read_bytes()
        has_avif_encode = bool(getattr(sr, 'HAS_AVIF_ENCODE', False))
        if case['suite'] == 'formats':
            if case['format'] == 'avif' and not has_avif_encode:
                expected = 'webp'
                fmt_option = ''
                # Verify explicit format='avif' returns structured unsupported error when encoder disabled.
                unsup = sr.process(data, getattr(sr, case['model']), scale=2, format='avif')
                assert isinstance(unsup, dict) and unsup.get('data') is None and unsup.get('errorCode') == 'unsupported', (
                    'Expected unsupported error for explicit avif encode when disabled: {!r}'.format(unsup)
                )
            else:
                expected = case['format']
                fmt_option = 'apng' if expected == 'apng' else ''
        else:
            expected = 'png'
            fmt_option = 'png'
        res = sr.process(data, getattr(sr, case['model']), scale=2, format=fmt_option)
        if isinstance(res, dict):
            logged_res = {k: ('<bytes:{}>'.format(len(v)) if isinstance(v, (bytes, bytearray, memoryview)) else v)
                          for k, v in res.items()}
        else:
            logged_res = res
        print('process_result=' + json.dumps(logged_res, ensure_ascii=False, default=str), flush=True)
        assert isinstance(res, dict), 'process failed: ' + sr.getLastError()
        output = res.get('data')
        fmt = res.get('format', '')
        tick = res.get('tick', 0.0)
        assert isinstance(output, bytes) and output, 'Empty output: ' + (res.get('error') or sr.getLastError())
        (directory / ('output.' + expected)).write_bytes(output)
        assert fmt.lower() in ({'jpg', 'jpeg'} if expected == 'jpg' else {expected}), 'Wrong returned format: ' + fmt
        metrics = []
        check_ori = prepared.get('check_orientation', True)
        with Image.open(io.BytesIO(output)) as image:
            container = {'jpg': 'JPEG', 'apng': 'PNG'}.get(expected, expected.upper())
            assert image.format == container, 'Wrong output container'
            count = getattr(image, 'n_frames', 1)
            references = prepared['references']
            assert count == len(references), 'Wrong frame count: {}'.format(count)
            for index, reference in enumerate(references):
                image.seek(index)
                # Output EXIF is intentionally ignored: test the stored pixels only.
                pixels = image.convert('RGB')
                pixels.save(directory / ('output_{}.png'.format(index)))
                with Image.open(directory / reference) as target:
                    metrics.append(fixtures.assert_reference(pixels, target, check_orientation=check_ori))
        details = dict(native_tick=tick, device=device, threads=threads, metrics=metrics,
                       output_format=expected, output_size=list(pixels.size))
        # PNG IHDR/BMP DIB describe the real output bit depth, not Pillow mode.
        if expected == 'png':
            details['output_bits_per_channel'] = output[24]
        elif expected == 'bmp':
            details['output_bits_per_pixel'] = int.from_bytes(output[28:30], 'little')
        (directory / 'worker.json').write_text(json.dumps(details, indent=2), encoding='utf-8')
    finally:
        if initialized:
            sr.stop()
            time.sleep(1)  # Native stop is asynchronous; bounded by parent timeout.


def execute_case(case, options, root):
    directory = root / case['name']
    result = dict(name=case['name'], suite=case['suite'], directory=case['name'],
                  status='failed', seconds=0, error='')
    start = time.monotonic()
    command = [sys.executable, '-B', str(Path(__file__).resolve()), '--worker', json.dumps(case),
               '--device', options.device, '--threads', str(options.threads), '--gpu', str(options.gpu),
               '--jobs', str(options.jobs), '--output', str(directory)]
    if options.models:
        command += ['--models', options.models]
    try:
        process = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=options.timeout)
        (directory / 'worker.log').write_bytes(process.stdout)
        log = process.stdout.decode('utf-8', errors='replace')
        if process.returncode:
            result['error'] = 'Worker exit {}\n{}'.format(process.returncode, log[-6000:])
        else:
            details = json.loads((directory / 'worker.json').read_text(encoding='utf-8'))
            if not isinstance(details, dict) or not details.get('metrics'):
                raise ValueError('Worker did not produce validated frame metrics')
            result.update(status='passed', metadata=details)
    except subprocess.TimeoutExpired as error:
        (directory / 'worker.log').write_bytes(error.stdout or b'')
        result.update(status='timeout', error='Worker timed out after {}s'.format(options.timeout))
    except Exception:
        result.update(status='failed', error=traceback.format_exc())
    result['seconds'] = time.monotonic() - start
    return result


def schedule(cases, options, root, update):
    """Run cases in parallel up to options.jobs; callbacks/report writes stay on main thread."""
    if options.jobs <= 1:
        for case in cases:
            update(execute_case(case, options, root))
        return
    with ThreadPoolExecutor(max_workers=options.jobs) as pool:
        futures = [pool.submit(execute_case, case, options, root) for case in cases]
        for future in as_completed(futures):
            update(future.result())


def main():
    if sys.flags.optimize:
        print('Do not disable assertions with -O/PYTHONOPTIMIZE.', file=sys.stderr)
        return 1
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--suite', choices=('all', 'codec', 'convert', 'formats', 'bitdepth', 'orientation', 'models'), default='all')
    parser.add_argument('--source', default=str(Path(__file__).resolve().parent.parent / '0.jpg'))
    parser.add_argument('--models', help='Model root directory (defaults to auto-detected repo/test models/)')
    parser.add_argument('--device', choices=('auto', 'cpu', 'gpu'), default='auto')
    parser.add_argument('--threads', type=int, default=0, help='0: 1 CPU thread when jobs>1, else up to 4')
    parser.add_argument('--jobs', type=int, default=8, help='Maximum simultaneous worker processes across all suites')
    parser.add_argument('--gpu', type=int, default=0)
    parser.add_argument('--timeout', type=float, default=300)
    parser.add_argument('--output', help='New or empty persistent results directory')
    parser.add_argument('--worker', help=argparse.SUPPRESS)
    options = parser.parse_args()
    if options.jobs < 1 or options.threads < 0 or options.timeout <= 0:
        parser.error('jobs/timeout must be positive; threads must be nonnegative')
    if options.models:
        options.models = str(Path(options.models).resolve())
    elif not options.worker:
        options.models = default_models_dir()
    if options.worker:
        try:
            worker(json.loads(options.worker), options, Path(options.output))
            return 0
        except Exception:
            traceback.print_exc()
            return 1
    root = Path(options.output).resolve() if options.output else Path(__file__).resolve().parent / 'results' / (
        datetime.now().strftime('%Y%m%d_%H%M%S') + '_' + uuid4().hex[:8])
    if root.exists() and (not root.is_dir() or any(root.iterdir())):
        parser.error('--output must be new or empty')
    root.mkdir(parents=True, exist_ok=True)
    from report import write_reports
    environment = dict(python=sys.executable, source=str(Path(options.source).resolve()),
                       device=options.device, jobs=options.jobs, threads=options.threads, models=options.models)
    results = []
    fatal = ''
    print('Results: ' + str(root), flush=True)
    try:
        source = Path(options.source).resolve()
        environment['source_sha256'] = hashlib.sha256(source.read_bytes()).hexdigest()
        shutil.copyfile(source, root / ('source' + source.suffix))
        from PIL import Image, ImageOps
        with Image.open(source) as original:
            base = ImageOps.exif_transpose(original).convert('RGB')
            base.resize((96, max(1, round(base.height * 96 / base.width))), Image.Resampling.LANCZOS).save(root / 'base.png')
        import fixtures
        from sr_vulkan import sr_vulkan as sr
        environment['extension'] = sr.__file__
        environment['extension_sha256'] = hashlib.sha256(Path(sr.__file__).read_bytes()).hexdigest()
        environment['version'] = sr.getVersion() if hasattr(sr, 'getVersion') else ''
        environment['has_auto_transform'] = hasattr(sr, 'setAutoTransform')
        has_avif_encode = bool(getattr(sr, 'HAS_AVIF_ENCODE', False))
        environment['has_avif_encode'] = has_avif_encode
        # Model enumeration is pure Python; do not initialize native in parent.
        names = []
        if options.suite in ('all', 'models'):
            from sr_vulkan import enum
            names = enum.AllModelNames
        cases = make_cases(options.suite, names, has_avif_encode=has_avif_encode)
        for case in cases:
            results.append(dict(name=case['name'], suite=case['suite'], directory=case['name'], status='pending',
                                seconds=0, error='', case=case))
        write_reports(root, environment, results)
        runnable = []
        for case, entry in zip(cases, results):
            directory = root / case['name']
            directory.mkdir()
            try:
                if case['suite'] == 'codec':
                    metadata = {'codec_test': case['codec_test']}
                else:
                    prepare = fixtures.prepare_convert if case['suite'] == 'convert' else fixtures.prepare
                    metadata = prepare(case, source, directory)
                (directory / 'prepared.json').write_text(json.dumps(metadata, indent=2), encoding='utf-8')
                entry['metadata'] = metadata
                runnable.append(case)
            except Exception:
                entry.update(status='failed', error='Fixture preparation failed:\n' + traceback.format_exc())
        by_name = {entry['name']: entry for entry in results}

        last_report = time.monotonic()

        def update(result):
            nonlocal last_report
            entry = by_name[result['name']]
            metadata = dict(entry.get('metadata', {}))
            metadata.update(result.pop('metadata', {}))
            entry.update(result, metadata=metadata)
            print('{} {} {:.2f}s'.format(entry['status'], entry['name'], entry['seconds']), flush=True)
            now = time.monotonic()
            if now - last_report >= 2.0:
                write_reports(root, environment, results)
                last_report = now

        schedule(runnable, options, root, update)
    except Exception:
        fatal = traceback.format_exc()
        print(fatal, file=sys.stderr)
    finally:
        summary = write_reports(root, environment, results, fatal)
    print('Report: ' + str(root / 'report.html'), flush=True)
    return 0 if summary['successful'] else 1


if __name__ == '__main__':
    sys.exit(main())
