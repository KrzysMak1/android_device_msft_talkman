"""Clark CPP gain-knots source and extraction contract.

Only public source/metadata is read. The real installer is exercised on its
public C wrapper in temporary directories. No tuning header is materialized,
no generator, emulator, proprietary donor, CPP library or camera runs. A Clark
build (even cppknots=0) needs an owner-local extraction rerun using the original
three Windows inputs and Unicorn; matching the recorded header hash and a real
product build remain separate acceptance steps.
"""
import ast
import hashlib
import os
from pathlib import Path
import subprocess
import tempfile
from types import SimpleNamespace
import unittest

ROOT = Path(__file__).resolve().parents[2]
CAMERA = ROOT / 'camera-clark'
EXTRACT = CAMERA / 'extract'
SOURCE = EXTRACT / 'vendor-tree/talkman_cpp_chromatix.c'
WRAPPER = '@vendor/talkman_cpp_chromatix.c'
HEADER = '@vendor/talkman_cpp_n1_knots_data.h'
WRAPPER_SHA = '50d3ef925ed78b8e17f7c168d61ebfa87414b3c985dd97951eb6c838dceb3df9'
HEADER_SHA = '7ee51c73aa24b80923ac45ba87fe639a82139e4afab22c7a520c3e8cbdf720ff'
WINDOWS_INPUTS = 'qccamcore8992.sys|0AEACA05.dcc|0A214001.dcc'
OLD_WRAPPER = '74b9830c26f607f55864760c7ae0667318329ad1'
OLD_WINGEN = '950bd5aa69eb98918141b21ca98c22e7b427006c'
OLD_MANIFEST = '280d368c914bdbb6697bb892ed155922167764cf'


def sha(data):
    return hashlib.sha256(data).hexdigest()


def historical_public_blob(blob):
    # Full repository history is needed for the real old-source regression.
    # Never lazy-fetch an absent object or consult a private/vendor payload.
    return subprocess.check_output(['git', 'cat-file', 'blob', blob], cwd=ROOT,
                                   env=dict(os.environ, GIT_NO_LAZY_FETCH='1'))


def definitions(path, wanted):
    nodes = [n for n in ast.parse(path.read_text()).body
             if getattr(n, 'name', '') in wanted]
    assert {n.name for n in nodes} == wanted
    return nodes


def installer_api():
    # Compile only these real public functions/classes. No extractor init,
    # import of the Windows table generators or any other extraction stage.
    nodes = definitions(EXTRACT / 'extract_all.py',
                        {'Row', 'load_manifest', 'sha_of', 'status_of', 'Ctx', 'stage_vendor_tree'})
    hash_nodes = definitions(EXTRACT / 'winfw.py', {'sha256_file'})
    hash_ns = {'hashlib': hashlib}
    exec(compile(ast.Module(body=hash_nodes, type_ignores=[]), '<public sha256_file>', 'exec'), hash_ns)
    ns = {'os': os, 'hashlib': hashlib, 'HERE': str(EXTRACT),
          'winfw': SimpleNamespace(sha256_file=hash_ns['sha256_file'])}
    exec(compile(ast.Module(body=nodes, type_ignores=[]), '<public vendor-text installer>', 'exec'), ns)
    return ns


def manifest_rows(raw):
    rows = [line.split('\t') for line in raw.splitlines()
            if line.strip() and not line.startswith('#')]
    assert all(len(r) == 5 for r in rows)
    result = {r[3]: r for r in rows}
    assert len(result) == len(rows)
    return result


def named_ast(source):
    tree = ast.parse(source)
    functions = {n.name: n for n in tree.body if isinstance(n, ast.FunctionDef)}
    values = {n.targets[0].id: n.value for n in tree.body if isinstance(n, ast.Assign)
              and len(n.targets) == 1 and isinstance(n.targets[0], ast.Name)}
    return functions, values


class ClarkCPPKnots(unittest.TestCase):
    def setUp(self):
        self.api = installer_api()
        rows = self.api['load_manifest'](EXTRACT / 'sha256-manifest.txt')
        wrappers = [r for r in rows if r.path == WRAPPER]
        self.assertEqual(len(wrappers), 1)
        self.wrapper = wrappers[0]
        self.headers = [r for r in rows if r.path == HEADER]

    def test_exact_public_wrapper_and_all_vendor_source_hashes(self):
        self.assertEqual((self.wrapper.sha, self.wrapper.size), (WRAPPER_SHA, 19917))
        self.assertEqual((sha(SOURCE.read_bytes()), SOURCE.stat().st_size), (WRAPPER_SHA, 19917))
        rows = [r for r in self.api['load_manifest'](EXTRACT / 'sha256-manifest.txt')
                if r.group == 'vendor-tree']
        self.assertEqual(len(rows), 9)
        for row in rows:
            with self.subTest(path=row.path):
                self.assertEqual(row.path, '@vendor/' + Path(row.source).name)
                self.assertEqual(row.source, 'vendor-tree/' + Path(row.source).name)
                data = (EXTRACT / row.source).read_bytes()  # public source only
                self.assertEqual((row.sha, row.size), (sha(data), len(data)))

    def test_fresh_old_and_current_actual_wrapper_install(self):
        old = historical_public_blob(OLD_WRAPPER)
        self.assertEqual((sha(old), len(old)),
                         ('adf8deaad35997b2639f79f5b01bfc365906a438b23a1d2611e987df5ee42ae0', 18893))
        for existing in (None, old, SOURCE.read_bytes()):
            with self.subTest(existing_sha=sha(existing) if existing else 'missing'), tempfile.TemporaryDirectory() as d:
                args = SimpleNamespace(out=str(Path(d) / 'proprietary'), allow_mismatch=False)
                ctx = self.api['Ctx'](args, [self.wrapper])
                target = Path(d) / 'talkman_cpp_chromatix.c'
                self.assertEqual(Path(self.wrapper.target(ctx.out)), target)
                if existing is not None:
                    target.write_bytes(existing)
                todo = [] if existing is not None and sha(existing) == WRAPPER_SHA else [self.wrapper]
                self.assertEqual(ctx.todo('vendor-tree'), todo)
                self.api['stage_vendor_tree'](ctx)
                self.assertFalse(ctx.refused)
                self.assertEqual((sha(target.read_bytes()), target.stat().st_size), (WRAPPER_SHA, 19917))
                self.assertEqual(ctx.todo('vendor-tree'), [])

    def test_wrong_public_wrapper_refused_without_overwriting(self):
        data = SOURCE.read_bytes()
        for existing in (None, data):
            with self.subTest(existing=existing is not None), tempfile.TemporaryDirectory() as d:
                args = SimpleNamespace(out=str(Path(d) / 'proprietary'), allow_mismatch=False)
                ctx = self.api['Ctx'](args, [self.wrapper])
                target = Path(d) / 'talkman_cpp_chromatix.c'
                if existing is not None:
                    target.write_bytes(existing)
                corrupt = data + b'\n/* changed public source */\n'
                self.assertFalse(ctx.install(self.wrapper, data=corrupt))
                self.assertEqual(ctx.refused, {WRAPPER: sha(corrupt)})
                self.assertFalse(target.with_suffix('.c.part').exists())
                if existing is None:
                    self.assertFalse(target.exists())
                else:
                    self.assertEqual(target.read_bytes(), existing)

    def test_mandatory_generated_header_exact_owner_metadata(self):
        self.assertEqual(len(self.headers), 1, 'missing owner-generated knots header row')
        row = self.headers[0]
        self.assertEqual((row.sha, row.size, row.group, row.source),
                         (HEADER_SHA, 20465, 'lumia', 'win:table:cppn1k:' + WINDOWS_INPUTS))
        with tempfile.TemporaryDirectory() as d:
            ctx = self.api['Ctx'](SimpleNamespace(out=str(Path(d) / 'proprietary'),
                                                   allow_mismatch=False), [row])
            dest = Path(d) / 'talkman_cpp_n1_knots_data.h'
            self.assertEqual(Path(row.target(ctx.out)), dest)
            self.assertEqual(ctx.todo('lumia'), [row])
            # Refuse bad output, not generate a dummy table. Test does not
            # create the header or exercise stage_lumia/owner-supplied files.
            self.assertFalse(ctx.install(row, data=b'not a generated table'))
            self.assertFalse(dest.exists())
            self.assertEqual(ctx.todo('lumia'), [row])
            self.assertIn(HEADER, ctx.refused)

    def test_all_old_manifest_rows_preserved_except_updated_wrapper(self):
        old = manifest_rows(historical_public_blob(OLD_MANIFEST).decode())
        new = manifest_rows((EXTRACT / 'sha256-manifest.txt').read_text())
        self.assertEqual(set(new), set(old) | {HEADER})
        self.assertEqual({k: v for k, v in old.items() if k != WRAPPER},
                         {k: v for k, v in new.items() if k not in (WRAPPER, HEADER)})
        self.assertEqual(old[WRAPPER][2:], new[WRAPPER][2:])
        self.assertEqual(new[WRAPPER][:2], [WRAPPER_SHA, '19917'])

    def test_real_make_preflight_missing_header_no_placeholders(self):
        mk = CAMERA / 'clark-vendor.mk'
        self.assertIn('$(TALKMAN_CLARK_VENDOR)/talkman_cpp_n1_knots_data.h \\\n', mk.read_text())
        # Execute the actual Make guard in an empty directory; no stand-in
        # vendor binaries, modules or generated headers, no product build.
        with tempfile.TemporaryDirectory() as d:
            proc = subprocess.run(['make', '--no-print-directory', '-f', str(mk)],
                                  cwd=d, capture_output=True, text=True)
            self.assertNotEqual(proc.returncode, 0)
            self.assertIn('TALKMAN_CAMERA_FAMILY=clark: missing', proc.stderr)
            self.assertIn('vendor/msft/talkman-camera-clark/talkman_cpp_n1_knots_data.h', proc.stderr)
            self.assertIn('run device/msft/talkman/camera-clark/extract/extract-all.sh', proc.stderr)

    def test_new_generator_registration_uses_existing_owner_path_only(self):
        _, defs = named_ast((EXTRACT / 'wintables.py').read_text())
        actual = {ast.literal_eval(k): v for k, v in zip(defs['GENERATORS'].keys, defs['GENERATORS'].values)}
        self.assertIn('cppn1k', actual)
        self.assertEqual(ast.unparse(actual['cppn1k']), "_wingen('cpp_n1_knots_data_h')")
        self.assertEqual(ast.unparse(actual['cppn1']), "_wingen('cpp_n1_data_h')")
        stage = ast.unparse(definitions(EXTRACT / 'extract_all.py', {'stage_lumia'})[0])
        self.assertIn("files = [ws.find(n) for n in k[3].split('|')]", stage)
        self.assertIn("if all(files):", stage)
        self.assertIn("data = wintables.GENERATORS[k[2]](*[open(f, 'rb').read() for f in files])", stage)
        self.assertIn('if data is not None:\n            ctx.install(r, data=data)', stage)

    def test_actual_knots_generator_metadata_and_unchanged_old_functions(self):
        old, olddefs = named_ast(historical_public_blob(OLD_WINGEN).decode())
        new, newdefs = named_ast((EXTRACT / 'wingen.py').read_text())
        self.assertIn('KNOTS_WINDOWS', newdefs)
        values = ast.literal_eval(newdefs['KNOTS_WINDOWS'])
        self.assertEqual(values, [(1., 2.5, 1), (3., 4., 3), (4., 6., 4),
                                  (6., 8., 6), (8., 16., 8), (16., 32., 16)])
        self.assertEqual(ast.dump(olddefs['KNOTS']), ast.dump(newdefs['KNOTS']))
        for name, oldfn in old.items():
            if name != 'fmt_rows':
                self.assertEqual(ast.dump(oldfn), ast.dump(new[name]), name)
        # The old formatter's default is its actual original knots, and only
        # the source of the row-label numbers is parameterized.
        fmt = ast.unparse(new['fmt_rows'])
        self.assertEqual(fmt.split('\n')[0], 'def fmt_rows(name, rows, knots=KNOTS):')
        normalized = fmt.replace(', knots=KNOTS)', ')').replace('knots[i]', 'KNOTS[i]')
        self.assertEqual(normalized, ast.unparse(old['fmt_rows']))
        collector = ast.unparse(new['collect_sensor_windows_knots'])
        for clause in ('run = make_autotuner(core_sys, dcc, is_rear)',
                       'for i, (g0, g1, gain) in enumerate(KNOTS_WINDOWS):',
                       'ag = min(gain, 8) * 256', 'dg = gain * 65536 // ag',
                       'if (len(w), len(t)) != (96, 120):',
                       'wnr_rows.append(hw420_to_row(w, g0, g1, lux0, lux1, is_tnr=False))',
                       'tnr_rows.append(hw420_to_row(t[24:], g0, g1, lux0, lux1, is_tnr=True))'):
            self.assertIn(clause, collector)
        self.assertNotIn('asf_rows', collector)
        for g0, g1, gain in values:  # pure integer arithmetic, never AutoTuner
            ag = min(gain, 8) * 256
            dg = gain * 65536 // ag
            self.assertEqual(ag * dg, gain * 65536)
            self.assertLess(g0, g1)
            self.assertLessEqual(g0, gain)
        renderer = ast.unparse(new['cpp_n1_knots_data_h'])
        for clause in ('collect_sensor_windows_knots(core_sys, rear_dcc, True)',
                       'collect_sensor_windows_knots(core_sys, front_dcc, False)',
                       "fmt_rows('n1k_dyn_wnr_rows', wnr, KNOTS_WINDOWS)",
                       "fmt_rows('n1k_dyn_tnr_rows', tnr, KNOTS_WINDOWS)",
                       "'#if TALKMAN_CPP_FRONT'"):
            self.assertIn(clause, renderer)
        self.assertIn('row = bytearray(224)', ast.unparse(new['hw420_to_row']))

    def test_opt_in_only_wnr_tnr_table_choice_no_asf_or_fallback_change(self):
        c = SOURCE.read_text()
        old = historical_public_blob(OLD_WRAPPER).decode()
        self.assertIn('#include "talkman_cpp_n1_knots_data.h"', c)
        self.assertIn('return property_mode("persist.vendor.camera.talkman.re16.cppknots") == 1;', c)
        self.assertIn("if (__system_property_get(property, value) == 1 && (value[0] == '1' || value[0] == '2'))", c)
        self.assertIn('return 0;', c.split('static int property_mode', 1)[1].split('static void set_trigger', 1)[0])
        self.assertNotIn('persist.vendor.camera.talkman.re16.cppknots=', (CAMERA / 'properties.mk').read_text())
        dyn = c.split('static void configure_n1_cppdyn(', 1)[1].split('static void configure_n1_tnrwin(', 1)[0]
        self.assertIn('bool do_wnr = data[WNR_CONTROL] == 1;', dyn)
        self.assertIn('memcpy(data + ASF_ROWS, n1_dyn_asf_rows, sizeof(n1_dyn_asf_rows));', dyn)
        self.assertIn('windows_knots ? n1k_dyn_wnr_rows : n1_dyn_wnr_rows,', dyn)
        self.assertIn('sizeof(n1k_dyn_wnr_rows) == sizeof(n1_dyn_wnr_rows)', dyn)
        tnr = c.split('static void configure_n1_tnrwin(', 1)[1].split('static void configure_cpp(', 1)[0]
        self.assertIn('if (!TALKMAN_CPP_VIDEO && !rear_vf_snapshot)\n        return;', tnr)
        self.assertIn('if (property_mode("persist.vendor.camera.talkman.re16.tnrwin") != 1)\n        return;', tnr)
        self.assertIn('const bool rear_vf_snapshot = !TALKMAN_CPP_FRONT &&\n        strcmp(TALKMAN_CPP_NAME, "snapshot") == 0;', tnr)
        self.assertIn('windows_knots ? n1k_dyn_tnr_rows : n1_dyn_tnr_rows,', tnr)
        self.assertIn('sizeof(n1k_dyn_tnr_rows) == sizeof(n1_dyn_tnr_rows)', tnr)
        cfg = c.split('static void configure_cpp(', 1)[1]
        self.assertIn('if (property_mode("persist.vendor.camera.talkman.re16.cppdyn") == 1) {', cfg)
        self.assertEqual(c.split('    if (TALKMAN_CPP_FRONT) {', 1)[1],
                         old.split('    if (TALKMAN_CPP_FRONT) {', 1)[1])
        self.assertIn('pthread_once(&init, configure_cpp);', cfg)
        mk = (EXTRACT / 'vendor-tree/Android.mk').read_text()
        self.assertIn('LOCAL_SRC_FILES := talkman_cpp_chromatix.c talkman_cpp_chromatix_data.S', mk)
        self.assertIn('TALKMAN_CPP_VIDEO_PROFILES := video video_4k video_ihdr video_ihdr_4k hfr_120', mk)
        self.assertIn('$(eval $(call talkman-cpp-provider,fullres_vf,snapshot,1))', mk)


if __name__ == '__main__':
    unittest.main()
