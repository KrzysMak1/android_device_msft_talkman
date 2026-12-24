"""Neutral parser/command tests only. Never invoke SDK tools on an APK."""
from pathlib import Path
import hashlib
import importlib.util
import os
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

SCRIPT=Path(__file__).resolve().parents[1]/'verify-lumia-camera-apk.py'
SPEC=importlib.util.spec_from_file_location('verify_lumia_camera_apk',SCRIPT)
V=importlib.util.module_from_spec(SPEC)
sys.modules[SPEC.name]=V
SPEC.loader.exec_module(V)

CERT='ab'*32
OTHER='cd'*32
PIN='fbf66d1338880a2298e9da1c7d0aa27e9b4fc13d9a75b62d0c3a46ff620db982'
README='Pinned original metadata\nAparatLumia.apk SHA-256:\n'+PIN+'\n'
SIGN=(
    'Verifies\nVerified using v1 scheme (JAR signing): false\n'
    'Verified using v2 scheme (APK Signature Scheme v2): true\n'
    'Verified using v3 scheme (APK Signature Scheme v3): true\n'
    'Verified using v3.1 scheme (APK Signature Scheme v3.1): false\n'
    'Verified using v4 scheme (APK Signature Scheme v4): false\n'
    'Verified for SourceStamp: false\nNumber of signers: 1\n'
    'Signer #1 certificate DN: CN=Neutral fixture\n'
    'Signer #1 certificate SHA-256 digest: '+CERT+'\n'
    'Signer #1 public key SHA-256 digest: '+OTHER+'\n'
)
def badging(version=9670,min_sdk=24,target=36,package='org.lineageos.lumiacamera'):
    return (f"package: name='{package}' versionCode='{version}' versionName='neutral' "
            "platformBuildVersionName='16' compileSdkVersion='36'\n"
            f"minSdkVersion:'{min_sdk}'\ntargetSdkVersion:'{target}'\n"
            "application-label:'neutral'\n")

class APKVerifyNeutral(unittest.TestCase):
    def test_exact_common_published_readme(self):
        self.assertEqual(V.readme_digest(README),PIN)
        declared=(SCRIPT.parents[1]/'apps/lumiacamera/README.md').read_text()
        self.assertEqual(V.readme_digest(declared),PIN)
        for text in ('', README+README, README.replace(PIN,OTHER),
                     README.replace(PIN,PIN+'a'),README.replace('SHA-256:','SHA256:')):
            with self.subTest(text=text[:50]),self.assertRaises(V.VerificationError):
                V.readme_digest(text)

    def test_single_actual_cert_distinct_from_public_key_and_source_stamp(self):
        self.assertEqual(V.parse_signer(SIGN),CERT)
        self.assertEqual(V.parse_signer(SIGN+'Source Stamp Signer certificate SHA-256 digest: '+OTHER+'\n'),CERT)
        self.assertEqual(V.parse_signer(SIGN.replace(CERT,CERT.upper())),CERT)

    def test_signer_failure_variants(self):
        cases=[
            SIGN.replace('Verifies','DOES NOT VERIFY'),
            SIGN.replace('Number of signers: 1','Number of signers: 2'),
            SIGN.replace('Number of signers: 1','Number of signers: 01'),
            SIGN+'Number of signers: 1\n',
            SIGN+'Signer #1 certificate SHA-256 digest: '+CERT+'\n',
            SIGN+'Signer #2 certificate SHA-256 digest: '+CERT+'\n',
            SIGN.replace('Signer #1 certificate SHA-256 digest:','Signer (minSdkVersion=24, maxSdkVersion=32) certificate SHA-256 digest:'),
            SIGN.replace('v3.1): false','v3.1): true'),
            SIGN.replace('certificate SHA-256 digest: '+CERT,'certificate SHA-256 digest: malformed'),
            SIGN.replace('Signer #1 certificate SHA-256 digest: '+CERT+'\n',''),
            SIGN+'WARNING: neutral warning\n',
            SIGN+'ERROR: neutral error\n',
            SIGN.replace('v2): true','v2): false').replace('v3): true','v3): false'),
            SIGN+'Source Stamp Signer certificate SHA-256 digest: bad\n',
            SIGN+'Source Stamp Signer certificate SHA-256 digest: '+OTHER+'\nSource Stamp Signer certificate SHA-256 digest: '+OTHER+'\n',
            SIGN+'Signer #2 certificate DN: CN=unexpected\n',
            SIGN+'Signer #1 certificate SHA-256 digest: '+CERT+' extra\n',
        ]
        for n,text in enumerate(cases):
            with self.subTest(n=n),self.assertRaises(V.VerificationError):
                V.parse_signer(text)

    def test_badging_exact_numeric_metadata_not_source_attestation(self):
        c=V.parse_badging(badging())
        self.assertEqual((c.package,c.version,c.min_sdk,c.target_sdk),
                         ('org.lineageos.lumiacamera',9670,24,36))
        self.assertFalse(c.debuggable)
        self.assertIsNone(c.max_sdk)
        old=V.parse_badging(badging(9668,26,35))
        V.validate_pair(old,c,CERT,CERT)
        V.validate_pair(V.parse_badging(badging(9668,32,32)),c,CERT,CERT)

    def test_badging_malformed_or_ambiguous(self):
        base=badging()
        cases=[
            '',base+base,base.replace("versionCode='9670'","versionCode='0'"),
            base.replace("versionCode='9670'","versionCode='-1'"),
            base.replace("versionCode='9670'","versionCode='2147483648'"),
            base.replace("versionCode='9670'","versionCode='9670' versionCode='9670'"),
            base.replace("name='org.lineageos.lumiacamera'","name='org.lineageos.lumiacamera' name='other'"),
            base.replace("versionCode='9670'","versionCode=9670"),
            base.replace("versionName='neutral'",''),
            base.replace("minSdkVersion:'24'","minSdkVersion:'Q'"),
            base.replace("targetSdkVersion:'36'","targetSdkVersion:'-1'"),
            base+"minSdkVersion:'24'\n",
            base+"targetSdkVersion:'36'\n",
            base.replace("versionName='neutral'","versionName='neutral' split='config.arm'"),
            base+"maxSdkVersion:'36'\nmaxSdkVersion:'37'\n",
            base+"application-debuggable\napplication-debuggable\n",
            base+"minSdkVersion : '24'\n",
            base+"package : name='org.lineageos.lumiacamera'\n",
            base+"WARNING: neutral badging warning\n",
            base.replace("versionName='neutral'","versionName='neutral' versionCodeMajor='1'"),
        ]
        for n,text in enumerate(cases):
            with self.subTest(n=n),self.assertRaises(V.VerificationError):
                V.parse_badging(text)

    def test_wrong_package_version_sdk_signer_and_release_flags(self):
        old=V.parse_badging(badging(9668))
        new=V.parse_badging(badging())
        for old_text,new_text,sig in (
            (badging(9667),badging(),CERT), (badging(9668,33,36),badging(),CERT),
            (badging(9668,32,31),badging(),CERT),
            (badging(9668,24,36,'other.package'),badging(),CERT),
            (badging(9668),badging(9668),CERT),
            (badging(9668),badging(9670,25,36),CERT),
            (badging(9668),badging(9670,24,35),CERT),
            (badging(9668),badging(package='other.package'),CERT),
            (badging(9668),badging()+'application-debuggable\n',CERT),
            (badging(9668),badging()+"maxSdkVersion:'36'\n",CERT),
            (badging(9668),badging(),OTHER),
        ):
            with self.assertRaises(V.VerificationError):
                V.validate_pair(V.parse_badging(old_text),V.parse_badging(new_text),CERT,sig)
        with self.assertRaises(V.VerificationError):
            V.validate_pair(old,new,CERT,'not-a-digest')

    def test_only_read_only_sdk_commands_no_shell(self):
        apk=Path('/owner path/candidate.apk')
        sign=Path('/sdk/build-tools/36.0.0/apksigner')
        aapt=Path('/sdk/build-tools/36.0.0/aapt2')
        with mock.patch.object(V,'run_checked',side_effect=[SIGN,badging()]) as run:
            meta,cert=V.inspect_metadata(apk,sign,aapt)
        self.assertEqual(meta.version,9670)
        self.assertEqual(cert,CERT)
        self.assertEqual(run.call_args_list,[
            mock.call([str(sign),'-J-enable-native-access=ALL-UNNAMED','verify','--verbose','--print-certs','-Werr',str(apk)]),
            mock.call([str(aapt),'dump','badging',str(apk)])])

    def test_command_status_stderr_timeout_and_execution_contract(self):
        args=['/sdk/build-tools/36.0.0/apksigner','verify','/owner path/old.apk']
        ok=subprocess.CompletedProcess(args,0,SIGN,'')
        with mock.patch.object(V.subprocess,'run',return_value=ok) as run:
            self.assertEqual(V.run_checked(args),SIGN)
        passed,kw=run.call_args
        self.assertEqual(passed,(args,))
        self.assertEqual(kw['stdin'],subprocess.DEVNULL)
        self.assertFalse(kw.get('shell',False))
        self.assertEqual(kw['env']['LC_ALL'],'C')
        for result in (subprocess.CompletedProcess(args,1,SIGN,''),
                       subprocess.CompletedProcess(args,0,SIGN,'error'),
                       subprocess.CompletedProcess(args,0,'','')):
            with mock.patch.object(V.subprocess,'run',return_value=result), self.assertRaises(V.VerificationError):
                V.run_checked(args)
        with mock.patch.object(V.subprocess,'run',side_effect=subprocess.TimeoutExpired(args,1)),self.assertRaises(V.VerificationError):
            V.run_checked(args)
        with mock.patch.object(V.subprocess,'run',side_effect=FileNotFoundError()),self.assertRaises(V.VerificationError):
            V.run_checked(args)

    def test_real_paths_neutral_files_only(self):
        with tempfile.TemporaryDirectory() as d:
            p=Path(d)/'neutral.txt';p.write_text('neutral only')
            q=Path(d)/'second.txt';q.write_text('different')
            self.assertEqual(V.checked_file(p,'neutral'),p)
            for path in (Path('relative'),Path(d),Path(d)/'missing',Path(d)/'line\nbreak'):
                with self.assertRaises(V.VerificationError): V.checked_file(path,'neutral')
            link=Path(d)/'link';link.symlink_to(p)
            hard=Path(d)/'hard';os.link(p,hard)
            with self.assertRaises(V.VerificationError): V.checked_file(link,'neutral')
            with self.assertRaises(V.VerificationError): V.ensure_distinct([p,hard])
            with self.assertRaises(V.VerificationError): V.ensure_distinct([p,p])
            V.ensure_distinct([p,q])
            exe=Path(d)/'tool';exe.write_text('neutral only')
            exe.chmod(0o600)
            with self.assertRaises(V.VerificationError): V.checked_file(exe,'tool',executable=True)
            exe.chmod(0o700)
            self.assertEqual(V.checked_file(exe,'tool',executable=True),exe)

    def test_neutral_hash_snapshot_not_an_apk(self):
        with tempfile.TemporaryDirectory() as d:
            p=Path(d)/'neutral.txt'; data=b'owner-neutral bytes'
            p.write_bytes(data)
            before=V.snapshot(p)
            self.assertEqual(before.sha256,hashlib.sha256(data).hexdigest())
            self.assertEqual(before,V.snapshot(p))
            p.write_bytes(data+b'changed')
            self.assertNotEqual(before,V.snapshot(p))

    def test_early_wrong_old_digest_never_runs_sdk(self):
        # Pure orchestration stubs; no file pretending to be an APK.
        paths=[Path('/neutral/old.apk'),Path('/neutral/new.apk'),
               Path('/sdk/build-tools/36.0.0/apksigner'),Path('/sdk/build-tools/36.0.0/aapt2')]
        with mock.patch.object(V,'checked_file',side_effect=paths), \
             mock.patch.object(V,'ensure_distinct'), \
             mock.patch.object(V,'snapshot',return_value=mock.Mock(sha256=OTHER)), \
             mock.patch.object(V,'inspect_metadata') as inspect:
            with self.assertRaises(V.VerificationError):
                V.verify_pair(*paths)
            inspect.assert_not_called()

    def test_neutral_orchestration_result_uses_real_checks_in_order(self):
        # Entirely mocked inputs/SDK outputs, not APK verification evidence.
        paths=[Path('/neutral/old.apk'),Path('/neutral/new.apk'),
               Path('/sdk/build-tools/36.0.0/apksigner'),Path('/sdk/build-tools/36.0.0/aapt2')]
        old=mock.Mock(sha256=PIN);new=mock.Mock(sha256=OTHER)
        with mock.patch.object(V,'checked_file',side_effect=paths), \
             mock.patch.object(V,'ensure_distinct'), \
             mock.patch.object(V,'snapshot',side_effect=[old,new,old,new]) as snap, \
             mock.patch.object(V,'inspect_metadata',side_effect=[(V.parse_badging(badging(9668)),CERT),(V.parse_badging(badging()),CERT)]) as inspect:
            result=V.verify_pair(*paths)
        self.assertEqual((result.old.version,result.candidate.version,result.old_sha256,
                          result.candidate_sha256,result.signer_sha256),(9668,9670,PIN,OTHER,CERT))
        self.assertEqual(snap.call_args_list,[mock.call(paths[0]),mock.call(paths[1]),
                                             mock.call(paths[0]),mock.call(paths[1])])
        self.assertEqual(inspect.call_args_list,[mock.call(paths[0],paths[2],paths[3]),
                                                mock.call(paths[1],paths[2],paths[3])])

    def test_orchestration_rejects_artifact_changed_during_verification(self):
        paths=[Path('/neutral/old.apk'),Path('/neutral/new.apk'),
               Path('/sdk/build-tools/36.0.0/apksigner'),Path('/sdk/build-tools/36.0.0/aapt2')]
        old=mock.Mock(sha256=PIN);new=mock.Mock(sha256=OTHER)
        changed=mock.Mock(sha256='ef'*32)
        with mock.patch.object(V,'checked_file',side_effect=paths), \
             mock.patch.object(V,'ensure_distinct'), \
             mock.patch.object(V,'snapshot',side_effect=[old,new,old,changed]), \
             mock.patch.object(V,'inspect_metadata',side_effect=[(V.parse_badging(badging(9668)),CERT),(V.parse_badging(badging()),CERT)]):
            with self.assertRaises(V.VerificationError):
                V.verify_pair(*paths)

if __name__=='__main__': unittest.main()
