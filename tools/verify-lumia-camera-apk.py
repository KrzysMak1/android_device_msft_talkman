#!/usr/bin/env python3
"""Read-only, owner-local verification of a signed Lumia Camera APK against its reviewed source manifest."""
import argparse
from dataclasses import dataclass
import hashlib
import os
from pathlib import Path
import re
import stat
import subprocess
import sys
import xml.etree.ElementTree as ET

PACKAGE = 'org.lineageos.lumiacamera'
OLD_VERSION = 9668
ANDROID_NS = "{http://schemas.android.com/apk/res/android}"
MAX_MANIFEST_BYTES = 1024 * 1024
OLD_SHA256 = 'fbf66d1338880a2298e9da1c7d0aa27e9b4fc13d9a75b62d0c3a46ff620db982'
README = Path(__file__).resolve().parents[1] / 'apps/lumiacamera/README.md'
HEX = re.compile(r'[0-9a-fA-F]{64}', re.ASCII)


class VerificationError(ValueError):
    """No integration approval may be inferred after a failed check."""


@dataclass(frozen=True)
class Metadata:
    package: str
    version: int
    version_name: str
    min_sdk: int
    target_sdk: int
    max_sdk: int | None
    debuggable: bool


@dataclass(frozen=True)
class Snapshot:
    identity: tuple
    sha256: str


@dataclass(frozen=True)
class VerifiedPair:
    old: Metadata
    candidate: Metadata
    old_sha256: str
    candidate_sha256: str
    signer_sha256: str


def readme_digest(text):
    lines = text.splitlines()
    markers = [i for i, line in enumerate(lines)
               if line.strip().startswith('AparatLumia.apk SHA-256')]
    if len(markers) != 1 or lines[markers[0]].strip() != 'AparatLumia.apk SHA-256:':
        raise VerificationError('Expected exactly one original APK SHA-256 marker in README.')
    value = next((line.strip() for line in lines[markers[0] + 1:] if line.strip()), '')
    if not HEX.fullmatch(value) or value.lower() != OLD_SHA256:
        raise VerificationError('README does not pin the expected existing 9668 artifact.')
    return value.lower()


def parse_signer(text):
    lines = [line.strip() for line in text.splitlines()]
    if lines.count('Verifies') != 1 or any(
            line.startswith(('DOES NOT VERIFY', 'ERROR:', 'WARNING:')) for line in lines):
        raise VerificationError('APK signature verification result missing or failed.')
    counts = [line for line in lines if line.startswith('Number of signers')]
    if counts != ['Number of signers: 1']:
        raise VerificationError('Exactly one APK signer is required.')
    schemes = {}
    certs = []
    stamp_certs = []
    for line in lines:
        if line.startswith('Verified using'):
            match = re.fullmatch(r'Verified using v([0-9.]+) scheme \([^\r\n]+\): (true|false)', line)
            if not match or match[1] in schemes:
                raise VerificationError('Malformed or duplicate signature scheme record.')
            schemes[match[1]] = match[2] == 'true'
        if line.startswith('Signer ') and not line.startswith('Signer #1 '):
            raise VerificationError('Ambiguous or rotated APK signer.')
        if 'certificate SHA-256 digest' in line:
            match = re.fullmatch(
                r'(Signer #1|Source Stamp Signer) certificate SHA-256 digest: ([0-9a-fA-F]{64})',
                line)
            if not match:
                raise VerificationError('Malformed or ambiguous certificate digest.')
            (certs if match[1] == 'Signer #1' else stamp_certs).append(match[2].lower())
    if schemes.get('3.1') or not any(schemes.get(v) for v in ('1', '2', '3')):
        raise VerificationError('Unsupported rotation or no verified APK signature scheme.')
    if len(certs) != 1 or len(stamp_certs) > 1:
        raise VerificationError('Exactly one unambiguous APK signing certificate is required.')
    return certs[0]


def positive_decimal(value):
    if not re.fullmatch(r'[1-9][0-9]{0,9}', value, re.ASCII) or int(value) > 2147483647:
        raise VerificationError('Missing or invalid positive numeric APK metadata.')
    return int(value)


def parse_badging(text):
    lines = [line.strip() for line in text.splitlines()]
    if any(line.upper().startswith(('WARNING:', 'ERROR:')) for line in lines):
        raise VerificationError('AAPT2 reported a warning or error.')
    packages = [line for line in lines if re.match(r'package(?:[:\s]|$)', line)]
    if len(packages) != 1 or not packages[0].startswith('package:'):
        raise VerificationError('Expected one package badging record.')
    rest = packages[0][len('package:'):]
    attrs = {}
    while rest:
        match = re.match(r" +([A-Za-z][A-Za-z0-9]*)='([^'\x00-\x1f\x7f]*)'", rest)
        if not match or match[1] in attrs:
            raise VerificationError('Malformed or duplicate package metadata field.')
        attrs[match[1]] = match[2]
        rest = rest[match.end():]
    if not attrs.get('name') or not attrs.get('versionName') or 'split' in attrs or 'versionCodeMajor' in attrs:
        raise VerificationError('Missing package identity or unsupported split/major version record.')
    version = positive_decimal(attrs.get('versionCode', ''))

    def sdk_field(key, optional=False):
        rows = [line for line in lines if re.match(re.escape(key)+r'(?:[:\s]|$)', line)]
        if optional and not rows:
            return None
        if len(rows) != 1:
            raise VerificationError('Missing or duplicate SDK metadata field.')
        match = re.fullmatch(re.escape(key)+r":'([0-9]+)'", rows[0], re.ASCII)
        if not match:
            raise VerificationError('Non-numeric or malformed SDK metadata.')
        return positive_decimal(match[1])

    debug = [line for line in lines if line.startswith('application-debuggable')]
    if debug not in ([], ['application-debuggable']):
        raise VerificationError('Malformed or duplicate debuggable flag.')
    return Metadata(attrs['name'], version, attrs['versionName'],
                    sdk_field('minSdkVersion'), sdk_field('targetSdkVersion'),
                    sdk_field('maxSdkVersion', optional=True), bool(debug))


def parse_candidate_manifest(data):
    """Read only the explicit ordinary versionCode of the reviewed source manifest."""
    if not 0 < len(data) <= MAX_MANIFEST_BYTES:
        raise VerificationError('Candidate source manifest missing or too large.')
    try:
        text = data.decode('utf-8', errors='strict')
        if '\x00' in text or '<!DOCTYPE' in text or '<!ENTITY' in text:
            raise VerificationError('Candidate source manifest DTD/entity declarations are not allowed.')
        root = ET.fromstring(text)
    except (UnicodeError, ET.ParseError) as exc:
        raise VerificationError('Invalid UTF-8 candidate source manifest XML.') from exc
    if (root.tag != 'manifest' or 'versionCode' in root.attrib
            or 'versionCodeMajor' in root.attrib or ANDROID_NS+'versionCodeMajor' in root.attrib):
        raise VerificationError('Unexpected or ambiguous source manifest version metadata.')
    version = positive_decimal(root.attrib.get(ANDROID_NS+'versionCode', ''))
    if version <= OLD_VERSION:
        raise VerificationError('Candidate source manifest versionCode must be newer than original 9668.')
    return version


def manifest_version(path, expected_snapshot):
    if path.parts[-4:] != ('app', 'src', 'main', 'AndroidManifest.xml'):
        raise VerificationError('Supply the reviewed app/src/main/AndroidManifest.xml.')
    with path.open('rb') as stream:
        data = stream.read(MAX_MANIFEST_BYTES + 1)
    if hashlib.sha256(data).hexdigest() != expected_snapshot.sha256:
        raise VerificationError('Candidate source manifest changed while reading.')
    return parse_candidate_manifest(data)


def validate_pair(old, candidate, old_cert, candidate_cert, expected_version):
    if old.package != PACKAGE or candidate.package != PACKAGE:
        raise VerificationError('Unexpected APK application ID.')
    if (type(expected_version) is not int or not OLD_VERSION < expected_version <= 2147483647
            or old.version != OLD_VERSION or candidate.version != expected_version
            or candidate.version <= old.version):
        raise VerificationError('Expected original 9668 and exact newer candidate source manifest versionCode.')
    if not 0 < old.min_sdk <= 32 or old.target_sdk < old.min_sdk:
        raise VerificationError('Existing artifact does not declare suitable numeric SDK versions.')
    if (candidate.min_sdk, candidate.target_sdk) != (24, 36) or candidate.max_sdk is not None or candidate.debuggable:
        raise VerificationError('Expected standalone release candidate with minSdk 24 and targetSdk 36.')
    if not HEX.fullmatch(old_cert) or not HEX.fullmatch(candidate_cert) or old_cert.lower() != candidate_cert.lower():
        raise VerificationError('APK signing certificates differ or are invalid.')


def checked_file(path, role, executable=False):
    """Require an explicit canonical regular file, not a path lookup or symlink."""
    path = Path(path)
    try:
        if (not path.is_absolute() or any(ord(c) < 32 or ord(c) == 127 for c in str(path))
                or path != path.resolve(strict=True)):
            raise VerificationError(f'{role}: use an absolute canonical file path.')
        st = path.stat()
        if not stat.S_ISREG(st.st_mode) or st.st_size <= 0 or (executable and not os.access(path, os.X_OK)):
            raise VerificationError(f'{role}: missing, empty, nonregular or nonexecutable file.')
    except (OSError, RuntimeError) as exc:
        raise VerificationError(f'{role}: unavailable canonical file.') from exc
    return path


def ensure_distinct(paths):
    identities = set()
    for path in paths:
        st = path.stat()
        identity = (st.st_dev, st.st_ino)
        if identity in identities:
            raise VerificationError('Input paths alias the same file.')
        identities.add(identity)


def stat_identity(st):
    return st.st_dev, st.st_ino, st.st_mode, st.st_size, st.st_mtime_ns, st.st_ctime_ns


def snapshot(path, max_bytes=None):
    before = path.stat()
    if path != path.resolve(strict=True) or not stat.S_ISREG(before.st_mode) or before.st_size <= 0:
        raise VerificationError('Artifact must remain a nonempty regular file.')
    if max_bytes is not None and before.st_size > max_bytes:
        raise VerificationError('Candidate source manifest exceeds the size limit.')
    identity = stat_identity(before)
    digest = hashlib.sha256()
    seen = 0
    with path.open('rb') as stream:
        if stat_identity(os.fstat(stream.fileno())) != identity:
            raise VerificationError('Artifact changed before hashing.')
        while True:
            count = 1024 * 1024
            if max_bytes is not None:
                count = min(count, max_bytes - seen + 1)
            part = stream.read(count)
            if not part:
                break
            seen += len(part)
            if max_bytes is not None and seen > max_bytes:
                raise VerificationError('Candidate source manifest grew beyond the size limit.')
            digest.update(part)
        if stat_identity(os.fstat(stream.fileno())) != identity:
            raise VerificationError('Artifact changed during hashing.')
    if path != path.resolve(strict=True) or stat_identity(path.stat()) != identity:
        raise VerificationError('Artifact changed after hashing.')
    return Snapshot(identity, digest.hexdigest())


def run_checked(args):
    """Run only the caller's trusted SDK tool with explicit read-only arguments."""
    try:
        result = subprocess.run(args, stdin=subprocess.DEVNULL, capture_output=True,
                                text=True, encoding='utf-8', errors='strict', check=False,
                                timeout=120, env=dict(os.environ, LC_ALL='C', LANG='C'))
    except (OSError, UnicodeError, subprocess.TimeoutExpired) as exc:
        raise VerificationError('SDK verification command could not complete.') from exc
    if result.returncode or result.stderr.strip() or not result.stdout.strip():
        raise VerificationError('SDK verification command failed, warned or returned no metadata.')
    return result.stdout


def inspect_metadata(apk, apksigner, aapt2):
    cert = parse_signer(run_checked(
        [str(apksigner), '-J-enable-native-access=ALL-UNNAMED', 'verify', '--verbose', '--print-certs', '-Werr', str(apk)]))
    meta = parse_badging(run_checked([str(aapt2), 'dump', 'badging', str(apk)]))
    return meta, cert


def verify_pair(existing, candidate, apksigner, aapt2, candidate_manifest):
    existing = checked_file(existing, 'Existing APK')
    candidate = checked_file(candidate, 'Candidate APK')
    apksigner = checked_file(apksigner, 'apksigner', executable=True)
    aapt2 = checked_file(aapt2, 'aapt2', executable=True)
    candidate_manifest = checked_file(candidate_manifest, 'Candidate source manifest')
    if existing.suffix != '.apk' or candidate.suffix != '.apk':
        raise VerificationError('Expected two explicit .apk files.')
    if apksigner.name != 'apksigner' or aapt2.name != 'aapt2' or apksigner.parent != aapt2.parent:
        raise VerificationError('Use apksigner and aapt2 from the same trusted SDK build-tools directory.')
    ensure_distinct([existing, candidate, apksigner, aapt2, candidate_manifest])
    manifest_snapshot = snapshot(candidate_manifest, max_bytes=MAX_MANIFEST_BYTES)
    expected_version = manifest_version(candidate_manifest, manifest_snapshot)
    expected = readme_digest(README.read_text(encoding='utf-8'))
    old_snapshot = snapshot(existing)
    if old_snapshot.sha256 != expected:
        raise VerificationError('Existing APK SHA-256 does not match the pinned original README.')
    candidate_snapshot = snapshot(candidate)
    if candidate_snapshot.sha256 == old_snapshot.sha256:
        raise VerificationError('Candidate bytes must differ from the original.')
    old, old_cert = inspect_metadata(existing, apksigner, aapt2)
    new, new_cert = inspect_metadata(candidate, apksigner, aapt2)
    validate_pair(old, new, old_cert, new_cert, expected_version)
    if snapshot(existing) != old_snapshot or snapshot(candidate) != candidate_snapshot:
        raise VerificationError('APK changed during verification; rerun on unchanged files.')
    if snapshot(candidate_manifest, max_bytes=MAX_MANIFEST_BYTES) != manifest_snapshot:
        raise VerificationError('Candidate source manifest changed during verification.')
    return VerifiedPair(old, new, old_snapshot.sha256, candidate_snapshot.sha256, old_cert)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--existing', type=Path, required=True, help='absolute original signed APK path')
    parser.add_argument('--candidate', type=Path, required=True, help='absolute candidate signed APK path')
    parser.add_argument('--candidate-manifest', type=Path, required=True,
                        help='absolute reviewed app/src/main/AndroidManifest.xml (declares expected versionCode)')
    parser.add_argument('--apksigner', type=Path, required=True, help='absolute trusted SDK apksigner')
    parser.add_argument('--aapt2', type=Path, required=True, help='absolute trusted SDK aapt2')
    args = parser.parse_args(argv)
    try:
        result = verify_pair(args.existing, args.candidate, args.apksigner, args.aapt2, args.candidate_manifest)
    except VerificationError as exc:
        print(f'NOT VERIFIED: {exc}', file=sys.stderr)
        return 1
    except (OSError, UnicodeError, RuntimeError):
        print('NOT VERIFIED: unable to read the pinned README, manifest or artifact.', file=sys.stderr)
        return 1
    print(f'Verified application ID: {PACKAGE}')
    print(f'Existing versionCode: {result.old.version} (SDK {result.old.min_sdk}/{result.old.target_sdk})')
    print(f'Candidate versionCode: {result.candidate.version} (SDK {result.candidate.min_sdk}/{result.candidate.target_sdk})')
    print(f'Existing APK SHA-256:  {result.old_sha256}')
    print(f'Candidate APK SHA-256: {result.candidate_sha256}')
    print(f'Matching single signer certificate SHA-256: {result.signer_sha256}')
    print('Read-only metadata/signature checks passed. No APK signed, installed or staged.')
    print('Candidate versionCode matched the explicitly supplied reviewed source manifest.')
    print('This does not attest the source tree, versionCodeMajor, ROM build or phone behavior.')
    return 0


if __name__ == '__main__':
    sys.exit(main())
