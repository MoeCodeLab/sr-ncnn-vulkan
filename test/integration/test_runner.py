"""Scheduling checks without initializing the native extension."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import subprocess
import tempfile
import threading
from types import SimpleNamespace
import unittest
from unittest.mock import patch

import run_tests


def options(**kwargs):
    values = dict(device='cpu', threads=0, gpu=0, timeout=1, models=None, jobs=8)
    values.update(kwargs)
    return SimpleNamespace(**values)


class RunnerTests(unittest.TestCase):
    def test_convert_matrix_and_no_initialization(self):
        import io
        import json
        import sys
        import fixtures
        from PIL import Image
        cases = run_tests.make_cases('convert', [], has_avif_encode=False)
        self.assertEqual(len(cases), 76)
        self.assertEqual(len({c['name'] for c in cases}), 76)
        self.assertTrue(any(c['target'] == 'gif' for c in cases))
        self.assertFalse(any(c['target'] == 'avif' for c in cases))
        self.assertIn('convert_png_to_gif', {c['name'] for c in cases})
        self.assertIn('convert_animation_gif_to_gif', {c['name'] for c in cases})
        self.assertIn('convert_animation_apng_to_gif', {c['name'] for c in cases})
        self.assertIn('convert_avif_to_webp', {c['name'] for c in cases})
        self.assertIn('convert_animation_gif_to_jxl', {c['name'] for c in cases})
        self.assertIn('convert_animation_avif_to_jxl', {c['name'] for c in cases})
        self.assertNotIn('convert_animation_apng_to_jxl', {c['name'] for c in cases})

        cases_enc = run_tests.make_cases('convert', [], has_avif_encode=True)
        self.assertEqual(len(cases_enc), 86)
        self.assertEqual(len({c['name'] for c in cases_enc}), 86)
        self.assertIn('convert_png_to_avif', {c['name'] for c in cases_enc})
        self.assertIn('convert_animation_gif_to_avif', {c['name'] for c in cases_enc})
        self.assertIn('convert_animation_avif_to_avif', {c['name'] for c in cases_enc})

        image = fixtures.pattern()
        buffer = io.BytesIO()
        image.save(buffer, format='PNG')
        # A fake module with no initialization API proves this branch is independent.
        fake = SimpleNamespace(
            convert=lambda data, fmt: {
                'data': buffer.getvalue(),
                'format': fmt,
                'inFormat': 'png',
                'inWidth': image.width,
                'inHeight': image.height,
                'outWidth': image.width,
                'outHeight': image.height,
                'bitDepth': 8,
                'modelIndex': -1,
                'isAnimated': False,
                'backId': 0,
                'tick': 0.001,
                'decodeTick': 0.0005,
                'procTick': 0.0,
                'encodeTick': 0.0005,
                'error': '',
                'errorCode': 'ok',
            },
            getLastError=lambda: 'codec error',
        )
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            image.save(root / 'reference.png')
            (root / 'input.png').write_bytes(buffer.getvalue())
            (root / 'prepared.json').write_text(json.dumps(dict(input='input.png', references=['reference.png'])))
            case = dict(suite='convert', format='png', target='png')
            with patch.dict(sys.modules, {'sr_vulkan': SimpleNamespace(sr_vulkan=fake)}):
                run_tests.worker(case, options(models='/missing'), root)
                fake.convert = lambda data, fmt: None
                with self.assertRaisesRegex(AssertionError, 'codec error'):
                    run_tests.worker(case, options(), root)
                fake.convert = lambda data, fmt: {'data': None, 'format': '', 'error': 'decode failed', 'errorCode': 'io_error'}
                with self.assertRaisesRegex(AssertionError, 'decode failed'):
                    run_tests.worker(case, options(), root)

    def test_convert_jxl_animation_requires_both_correct_frames(self):
        import json
        import sys
        import fixtures
        first = fixtures.pattern()
        second = first.transpose(fixtures.Image.Transpose.FLIP_LEFT_RIGHT)
        case = dict(suite='convert', format='gif', target='jxl', animation=True)
        fake = SimpleNamespace(convert=lambda data, fmt: {
            'data': b'jxl',
            'format': fmt,
            'inFormat': 'gif',
            'inWidth': first.width,
            'inHeight': first.height,
            'outWidth': first.width,
            'outHeight': first.height,
            'bitDepth': 8,
            'modelIndex': -1,
            'isAnimated': True,
            'backId': 0,
            'tick': 0.001,
            'decodeTick': 0.0005,
            'procTick': 0.0,
            'encodeTick': 0.0005,
            'error': '',
        })
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / 'input.gif').write_bytes(b'gif')
            first.save(root / 'reference.png')
            second.save(root / 'reference_frame1.png')
            (root / 'prepared.json').write_text(json.dumps(dict(input='input.gif',
                references=['reference.png', 'reference_frame1.png'])))
            with patch.dict(sys.modules, {'sr_vulkan': SimpleNamespace(sr_vulkan=fake)}), \
                    patch('fixtures.detect_format', return_value='jxl'):
                for frames in ([first, second], [first], [first, first], [second, first]):
                    with patch('fixtures._decode_jxl_frames', return_value=frames):
                        if len(frames) == 2 and frames[0] is first and frames[1] is second:
                            run_tests.worker(case, options(), root)
                        else:
                            with self.assertRaises(AssertionError):
                                run_tests.worker(case, options(), root)

    def test_matrix(self):
        import codec_cases
        cases = run_tests.make_cases('all', ['MODEL_A', 'MODEL_A_TTA'])
        self.assertEqual(len({c['name'] for c in cases}), len(cases))
        self.assertEqual(len([c for c in cases if c['suite'] == 'codec']), len(codec_cases.CODEC_CASE_NAMES))
        self.assertEqual(len([c for c in cases if c['suite'] == 'formats']), 9)
        self.assertEqual(len([c for c in cases if c['suite'] == 'orientation']), 80)
        self.assertEqual(len([c for c in cases if c['suite'] == 'bitdepth']), 14)
        self.assertEqual([c['model'] for c in cases if c['suite'] == 'models'], ['MODEL_A', 'MODEL_A_TTA'])

    def test_formats_avif_fallback_when_encoder_disabled(self):
        import io
        import json
        import sys
        import fixtures
        image = fixtures.pattern()
        scaled = image.resize((image.width * 2, image.height * 2))
        in_buf = io.BytesIO()
        out_buf = io.BytesIO()
        image.save(in_buf, format='AVIF', quality=100, subsampling='4:4:4')
        scaled.save(out_buf, format='WEBP', lossless=True)
        seen_formats = []

        def fake_process(data, model, scale=2, format=''):
            seen_formats.append(format)
            if format == 'avif':
                return {'data': None, 'format': '', 'error': 'AVIF encoder disabled', 'errorCode': 'unsupported'}
            return {
                'data': out_buf.getvalue(),
                'format': 'webp',
                'inFormat': 'avif',
                'inWidth': image.width,
                'inHeight': image.height,
                'outWidth': scaled.width,
                'outHeight': scaled.height,
                'bitDepth': 8,
                'modelIndex': model,
                'isAnimated': False,
                'tick': 0.01,
                'error': '',
                'errorCode': 'ok',
            }

        fake = SimpleNamespace(
            __file__='fake_sr_vulkan.pyd',
            HAS_AVIF_ENCODE=False,
            MODEL_WAIFU2X_CUNET_UP2X_DENOISE3X=17,
            init=lambda: 0,
            getGpuInfo=lambda: [],
            initSet=lambda gpu, threads=0: 0,
            process=fake_process,
            stop=lambda: 0,
            getLastError=lambda: '',
        )
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / 'input.avif').write_bytes(in_buf.getvalue())
            image.save(root / 'reference.png')
            (root / 'prepared.json').write_text(json.dumps(dict(input='input.avif', references=['reference.png'])))
            case = dict(suite='formats', format='avif', model='MODEL_WAIFU2X_CUNET_UP2X_DENOISE3X')
            with patch.dict(sys.modules, {'sr_vulkan': SimpleNamespace(sr_vulkan=fake)}), \
                    patch('run_tests.time.sleep'):
                run_tests.worker(case, options(models=None), root)
            details = json.loads((root / 'worker.json').read_text(encoding='utf-8'))
            self.assertEqual(details['output_format'], 'webp')
            self.assertEqual(seen_formats, ['avif', ''])

    def test_missing_source_still_creates_failure_report(self):
        import json
        import sys
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp) / 'report'
            with patch.object(sys, 'argv', ['run_tests.py', '--source', str(Path(tmp) / 'absent.jpg'),
                                          '--output', str(root)]):
                self.assertEqual(run_tests.main(), 1)
            summary = json.loads((root / 'summary.json').read_text(encoding='utf-8'))
            self.assertFalse(summary['successful'])
            self.assertIn('FileNotFoundError', summary['fatal_error'])
            self.assertTrue((root / 'report.html').is_file())

    def test_model_paths(self):
        self.assertEqual(run_tests.model_files('/models', 'MODEL_REALSR_DF2K_UP4X_TTA')[0],
                         Path('/models/realsr/REALSR_DF2K_UP4X.param'))
        model_list = [
            dict(name='REALSR_DF2K_UP4X', modelDir='realsr/models-DF2K', fileName='x4'),
            dict(name='WAIFU2X_CUNET_UP2X_DENOISE3X', modelDir='waifu2x/models-cunet', fileName='noise3_scale2.0x_model'),
            dict(name='MANGAJANAI_AUTO_UP2X', modelDir='janai', fileName=''),
        ]
        self.assertEqual(
            run_tests.model_files('/models', 'MODEL_REALSR_DF2K_UP4X_TTA', model_list),
            [Path('/models/realsr/models-DF2K/x4.param'), Path('/models/realsr/models-DF2K/x4.bin')],
        )
        self.assertEqual(
            run_tests.model_files('/models', 'MODEL_WAIFU2X_CUNET_UP2X_DENOISE3X', model_list),
            [Path('/models/waifu2x/models-cunet/noise3_scale2.0x_model.param'),
             Path('/models/waifu2x/models-cunet/noise3_scale2.0x_model.bin')],
        )
        self.assertEqual(run_tests.model_files('/models', 'MODEL_MANGAJANAI_AUTO_UP2X', model_list), [])

    def test_worker_calls_set_model_path_before_init_set(self):
        import io
        import json
        import sys
        import fixtures
        image = fixtures.pattern()
        scaled = image.resize((image.width * 2, image.height * 2))
        in_buf = io.BytesIO()
        out_buf = io.BytesIO()
        image.save(in_buf, format='PNG')
        scaled.save(out_buf, format='PNG')
        calls = []
        fake = SimpleNamespace(
            __file__='fake_sr_vulkan.pyd',
            MODEL_WAIFU2X_CUNET_UP2X_DENOISE3X=17,
            getModelList=lambda: [
                dict(name='WAIFU2X_CUNET_UP2X_DENOISE3X', modelDir='waifu2x/models-cunet', fileName='noise3_scale2.0x_model')
            ],
            init=lambda: (calls.append(('init',)) or 0),
            getGpuInfo=lambda: [],
            setModelPath=lambda path: (calls.append(('setModelPath', path)) or 0),
            initSet=lambda gpu, threads=0: (calls.append(('initSet', gpu, threads)) or 0),
            process=lambda data, model, scale=2, format='': {
                'data': out_buf.getvalue(),
                'format': 'png',
                'inFormat': 'png',
                'inWidth': image.width,
                'inHeight': image.height,
                'outWidth': scaled.width,
                'outHeight': scaled.height,
                'bitDepth': 8,
                'modelIndex': model,
                'isAnimated': False,
                'backId': 0,
                'tick': 0.01,
                'decodeTick': 0.001,
                'procTick': 0.008,
                'encodeTick': 0.001,
                'error': '',
            },
            stop=lambda: (calls.append(('stop',)) or 0),
            getLastError=lambda: '',
        )
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            models_root = root / 'models'
            model_dir = models_root / 'waifu2x' / 'models-cunet'
            model_dir.mkdir(parents=True)
            (model_dir / 'noise3_scale2.0x_model.param').write_text('p', encoding='utf-8')
            (model_dir / 'noise3_scale2.0x_model.bin').write_bytes(b'b')
            case_dir = root / 'case'
            case_dir.mkdir()
            (case_dir / 'input.png').write_bytes(in_buf.getvalue())
            image.save(case_dir / 'reference.png')
            (case_dir / 'prepared.json').write_text(json.dumps(dict(input='input.png', references=['reference.png'])))
            case = dict(suite='formats', format='png', model='MODEL_WAIFU2X_CUNET_UP2X_DENOISE3X')
            with patch.dict(sys.modules, {'sr_vulkan': SimpleNamespace(sr_vulkan=fake)}), \
                    patch('run_tests.time.sleep'):
                run_tests.worker(case, options(models=str(models_root)), case_dir)
        self.assertEqual([c[0] for c in calls], ['init', 'setModelPath', 'initSet', 'stop'])
        self.assertEqual(calls[1][1], str(models_root))

    def test_timeout_and_crash(self):
        case = run_tests.make_cases('formats', [])[0]
        for failure in (subprocess.TimeoutExpired('worker', 1, output=b'hung'), None):
            with tempfile.TemporaryDirectory() as tmp:
                root = Path(tmp)
                (root / case['name']).mkdir()
                with patch('run_tests.subprocess.run', side_effect=failure,
                           return_value=subprocess.CompletedProcess('worker', 99, b'crash')):
                    result = run_tests.execute_case(case, options(), root)
                self.assertEqual(result['status'], 'timeout' if failure else 'failed')
                self.assertTrue((root / case['name'] / 'worker.log').exists())

    def test_exit_zero_requires_valid_worker_result(self):
        import json
        case = run_tests.make_cases('formats', [])[0]
        for payload in (None, '{broken', '{}', json.dumps({'metrics': [{'reference_mae': 1}]})):
            with tempfile.TemporaryDirectory() as tmp:
                root = Path(tmp)
                folder = root / case['name']
                folder.mkdir()
                if payload is not None:
                    (folder / 'worker.json').write_text(payload, encoding='utf-8')
                with patch('run_tests.subprocess.run', return_value=subprocess.CompletedProcess('worker', 0, b'ok')):
                    result = run_tests.execute_case(case, options(), root)
                self.assertEqual(result['status'], 'passed' if payload and 'reference_mae' in payload else 'failed')

    def test_eight_native_jobs_overlap_and_callbacks_are_serial(self):
        cases = run_tests.make_cases('models', ['MODEL_' + str(i) for i in range(16)])
        barrier = threading.Barrier(8)
        lock = threading.Lock()
        active = 0
        peak = 0
        seen = []
        main_thread = threading.get_ident()

        def fake(case, opts, root):
            nonlocal active, peak
            with lock:
                active += 1
                peak = max(peak, active)
            barrier.wait(timeout=5)
            with lock:
                active -= 1
            return dict(name=case['name'], status='passed')

        def update(result):
            self.assertEqual(threading.get_ident(), main_thread)
            seen.append(result['name'])

        with patch('run_tests.execute_case', side_effect=fake):
            run_tests.schedule(cases, options(), Path('.'), update)
        self.assertEqual(peak, 8)
        self.assertEqual(len(seen), 16)
        self.assertEqual(set(seen), {c['name'] for c in cases})

    def test_jobs_one_is_sequential(self):
        cases = run_tests.make_cases('formats', []) + run_tests.make_cases('models', ['MODEL_A', 'MODEL_B'])
        seen = []
        with patch('run_tests.execute_case', side_effect=lambda c, o, r: dict(name=c['name'])):
            run_tests.schedule(cases, options(jobs=1), Path('.'), lambda r: seen.append(r['name']))
        self.assertEqual(seen, [c['name'] for c in cases])

    def test_non_model_suites_run_in_parallel(self):
        cases = run_tests.make_cases('formats', [])
        barrier = threading.Barrier(len(cases))
        lock = threading.Lock()
        active = 0
        peak = 0
        seen = []
        main_thread = threading.get_ident()

        def fake(case, opts, root):
            nonlocal active, peak
            with lock:
                active += 1
                peak = max(peak, active)
            barrier.wait(timeout=5)
            with lock:
                active -= 1
            return dict(name=case['name'], status='passed')

        def update(result):
            self.assertEqual(threading.get_ident(), main_thread)
            seen.append(result['name'])

        with patch('run_tests.execute_case', side_effect=fake):
            run_tests.schedule(cases, options(jobs=len(cases)), Path('.'), update)
        self.assertEqual(peak, len(cases))
        self.assertEqual(set(seen), {c['name'] for c in cases})


if __name__ == '__main__':
    unittest.main()
