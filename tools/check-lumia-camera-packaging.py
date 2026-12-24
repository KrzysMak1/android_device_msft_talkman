#!/usr/bin/env python3
"""Read-only byte-identity and packaging check for a previously verified 24 Clark APK."""
import argparse
from contextlib import ExitStack, contextmanager
import hashlib
import json
import os
from pathlib import Path
import re
import stat
import sys
import zipfile
import zlib

MODULE = 'AparatLumia'
APK = MODULE + '.apk'
SOURCE = 'device/msft/talkman/apps/lumiacamera/' + APK
INSTALLED = 'system/app/' + MODULE + '/' + APK
MEMBER = 'SYSTEM/app/' + MODULE + '/' + APK
TARGET_FILES = 'obj/PACKAGING/target_files_intermediates/lineage_talkman-target_files.zip'
CERTS = 'META/apkcerts.txt'
CERT_LINE = 'name="AparatLumia.apk" certificate="PRESIGNED" private_key="" partition="system"'
# Explicit conservative metadata limits; the APK itself is streamed.
MAX_MODULE_INFO = 256 * 1024 * 1024
MAX_CERTS = 16 * 1024 * 1024


class VerificationError(ValueError):
    pass


def fail(message):
    raise VerificationError(message)


def clean_path_text(text):
    """Permit canonical POSIX path spelling only, before Path normalizes it."""
    if (not isinstance(text, str) or not text or '\\' in text or
            any(ord(c) < 32 or ord(c) == 127 for c in text)):
        fail('Invalid path spelling.')
    parts = text[1:].split('/') if text.startswith('/') else text.split('/')
    if any(part in ('', '.', '..') for part in parts):
        fail('Path aliases, dot components and trailing separators are not allowed.')
    return Path(text)


def canonical_directory(text):
    path = clean_path_text(text)
    if not path.is_absolute() or path.resolve(strict=True) != path or not path.is_dir():
        fail('Use a canonical absolute directory, without symlink aliases.')
    return path


def file_identity(st):
    return (st.st_dev, st.st_ino, st.st_mode, st.st_size, st.st_mtime_ns, st.st_ctime_ns)


def check_file_identity(path, stream, identity):
    if (path.resolve(strict=True) != path or
            file_identity(path.lstat()) != identity or
            file_identity(os.fstat(stream.fileno())) != identity):
        fail('An input path or file changed during verification; stop writers and retry.')


@contextmanager
def stable_file(path):
    """Keep the same read-only descriptor and check its path/identity on success."""
    if path.resolve(strict=True) != path:
        fail('Symlinked input or parent is not allowed.')
    before = path.lstat()
    if not stat.S_ISREG(before.st_mode) or before.st_size <= 0:
        fail('A required input is not a nonempty regular file.')
    identity = file_identity(before)
    # O_NONBLOCK also avoids blocking if a raced path becomes a FIFO.
    fd = os.open(path, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK | os.O_CLOEXEC)
    with os.fdopen(fd, 'rb') as stream:
        check_file_identity(path, stream, identity)
        yield stream, identity
        check_file_identity(path, stream, identity)


def digest_stream(stream, expected_size):
    digest = hashlib.sha256()
    remaining = expected_size
    while remaining:
        block = stream.read(min(remaining, 1024 * 1024))
        if not block:
            fail('Truncated APK while hashing.')
        digest.update(block)
        remaining -= len(block)
    if stream.read(1):
        fail('Unexpected extra APK bytes while hashing.')
    return digest.hexdigest()


def bounded_text(stream, size, maximum):
    if not 0 < size <= maximum:
        fail('Missing or unexpectedly large metadata.')
    data = stream.read(size + 1)
    if len(data) != size:
        fail('Metadata length changed or differs from its declared size.')
    return data.decode('utf-8', errors='strict')


def unique_json_object(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            fail('Duplicate field or module in module-info.json.')
        result[key] = value
    return result


def reject_json_constant(_):
    fail('Invalid JSON constant in module-info.json.')


def exact_metadata_location(raw, root, expected):
    path = clean_path_text(raw)
    if (path if path.is_absolute() else root / path) != expected:
        fail('Module metadata refers to an unexpected source or installed path.')


def verify_module_info(text, root, source, staged):
    # Make emits module_name, class, path and installed. Merged JSON may contain
    # many unrelated modules; do not infer a second APK from a fuzzy search.
    data = json.loads(text, object_pairs_hook=unique_json_object,
                      parse_constant=reject_json_constant)
    if not isinstance(data, dict) or not isinstance(data.get(MODULE), dict):
        fail('Expected AparatLumia module not found in actual module-info.json.')
    record = data[MODULE]
    if record.get('module_name') != MODULE or record.get('class') != ['APPS']:
        fail('Unexpected AparatLumia module identity or class.')
    for key, wanted in (('path', source.parent), ('installed', staged)):
        paths = record.get(key)
        if not isinstance(paths, list) or len(paths) != 1:
            fail('AparatLumia must have exactly one source and one installed path.')
        exact_metadata_location(paths[0], root, wanted)
    for name, other in data.items():
        if not isinstance(other, dict):
            fail('Invalid module-info.json record.')
        installed = other.get('installed', [])
        if not isinstance(installed, list) or not all(isinstance(p, str) for p in installed):
            fail('Invalid installed-path metadata.')
        if name == MODULE:
            continue
        other_name = other.get('module_name')
        if (name.casefold() == MODULE.casefold() or
                isinstance(other_name, str) and other_name.casefold() == MODULE.casefold() or
                any(p.replace('\\', '/').rstrip('/').rsplit('/', 1)[-1].casefold() == APK.casefold()
                    for p in installed)):
            fail('Another module claims the AparatLumia name or APK path.')


def regular_zip_member(entry):
    mode = stat.S_IFMT(entry.external_attr >> 16)
    # Some ordinary ZIP writers omit a Unix file type. A regular member or
    # unspecified type is fine; explicit links/devices/directories are not.
    if entry.is_dir() or entry.external_attr & 0x10 or mode not in (0, stat.S_IFREG):
        fail('Expected a regular APK or certificate metadata ZIP member.')
    if entry.flag_bits & 1:
        fail('Encrypted ZIP member is not a reviewed build output.')
    if entry.compress_type not in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED):
        fail('Unsupported compression for reviewed target-files members.')


def verify_target_files(stream, expected_size, expected_hash):
    with zipfile.ZipFile(stream, 'r') as archive:
        seen = {}
        apk_entries = []
        cert_entries = []
        for entry in archive.infolist():
            name = entry.filename
            if entry.orig_filename != name:
                fail('ZIP member name was truncated or normalized.')
            # Directory entries use one trailing slash. Check spelling before
            # any normalization so a second aliased entry cannot be hidden.
            base = name[:-1] if name.endswith('/') else name
            path = clean_path_text(base)
            if path.is_absolute() or base in seen:
                fail('Duplicate, absolute or aliased ZIP member name.')
            seen[base] = entry
            if path.name.casefold() == APK.casefold():
                apk_entries.append(entry)
            if base.casefold() == CERTS.casefold():
                cert_entries.append(entry)
        if (len(apk_entries) != 1 or apk_entries[0].filename != MEMBER or
                len(cert_entries) != 1 or cert_entries[0].filename != CERTS):
            fail('Expected exactly one reviewed APK and META/apkcerts.txt in target-files.')
        apk, certs = apk_entries[0], cert_entries[0]
        regular_zip_member(apk)
        regular_zip_member(certs)
        for entry in (apk, certs):
            # A symlink/non-directory ancestor in the archive would make a
            # nested file ambiguous even when its own literal name is unique.
            for parent in Path(entry.filename).parents:
                ancestor = seen.get(str(parent))
                if ancestor is not None and (not ancestor.is_dir() or
                        stat.S_IFMT(ancestor.external_attr >> 16) not in (0, stat.S_IFDIR)):
                    fail('Expected ZIP member has a non-directory or aliased ancestor.')
        if apk.file_size != expected_size:
            fail('Packaged APK size differs from the verified input.')
        with archive.open(apk, 'r') as member:
            if digest_stream(member, expected_size) != expected_hash:
                fail('Packaged APK bytes differ from the verified input.')
        with archive.open(certs, 'r') as member:
            text = bounded_text(member, certs.file_size, MAX_CERTS)
        if not text.endswith('\n') or any(ord(c) < 32 and c != '\n' or ord(c) == 127 for c in text):
            fail('Unexpected apkcerts.txt record separators.')
        lines = text.split('\n')
        # Pinned Make _apkcerts_write_line: name, certificate, private_key,
        # optional compressed and partition. This module must be PRESIGNED in
        # system, uncompressed as an APK, with no private key field value.
        rows = [line for line in lines if APK.casefold() in line.casefold()]
        if rows != [CERT_LINE]:
            fail('Expected one exact PRESIGNED AparatLumia record in META/apkcerts.txt.')


def verify_packaging(android_root, product_out, verified_sha256):
    if not isinstance(verified_sha256, str) or not re.fullmatch(r'[0-9a-fA-F]{64}', verified_sha256):
        fail('Supply the exact candidate SHA-256 from the successful prior owner APK verification.')
    expected = verified_sha256.lower()
    try:
        root = canonical_directory(android_root)
        product = canonical_directory(product_out)
        if not product.is_relative_to(root) or product.relative_to(root).parts[-3:] != ('target', 'product', 'talkman'):
            fail('Use actual Talkman PRODUCT_OUT within the selected Android checkout.')
        source = root / SOURCE
        staged = product / INSTALLED
        metadata = product / 'module-info.json'
        target_files = product / TARGET_FILES
        with ExitStack() as stack:
            opened = [stack.enter_context(stable_file(path))
                      for path in (source, staged, metadata, target_files)]
            if len({ident[:2] for _, ident in opened}) != len(opened):
                fail('Required inputs alias the same filesystem object.')
            (src, src_id), (installed, inst_id), (info, info_id), (archive, _) = opened
            if src_id[3] != inst_id[3]:
                fail('Staged APK size differs from the source APK.')
            if digest_stream(src, src_id[3]) != expected:
                fail('Source APK differs from the previously verified SHA-256.')
            if digest_stream(installed, inst_id[3]) != expected:
                fail('Installed APK differs from the previously verified SHA-256.')
            verify_module_info(bounded_text(info, info_id[3], MAX_MODULE_INFO), root, source, staged)
            verify_target_files(archive, src_id[3], expected)
        return expected
    except VerificationError:
        raise
    except (OSError, ValueError, UnicodeError, RuntimeError, zipfile.BadZipFile, NotImplementedError, zlib.error, EOFError) as error:
        raise VerificationError('Required file, metadata or target-files ZIP could not be read reliably.') from error


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--android-root', required=True, help='canonical absolute Android checkout path')
    parser.add_argument('--product-out', required=True, help='canonical absolute Talkman PRODUCT_OUT')
    parser.add_argument('--verified-sha256', required=True, help='previously qualified candidate APK SHA-256')
    args = parser.parse_args(argv)
    try:
        digest = verify_packaging(args.android_root, args.product_out, args.verified_sha256)
    except VerificationError as error:
        print('NOT VERIFIED: ' + str(error), file=sys.stderr)
        return 1
    print('Packaging byte checks PASS: ' + digest)
    print('Source, installed and target-files APK bytes match the supplied digest; not signature verification.')
    print('No APK signed, extracted, staged or installed. No image, OTA or phone functionality attested.')
    return 0


if __name__ == '__main__':
    sys.exit(main())
