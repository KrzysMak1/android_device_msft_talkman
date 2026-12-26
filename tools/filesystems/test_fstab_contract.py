import unittest
from fstab_contract import compare

BASE = '''/dev/block/system /system ext4 ro,barrier=1 wait,check,first_stage_mount
/dev/block/vendor /vendor ext4 ro,barrier=1 wait,verify=/dev/block/metadata,first_stage_mount
/dev/block/userdata /data ext4 noatime,nosuid,nodev,data=ordered wait,check,forcefdeorfbe=/dev/block/metadata
/dev/block/cache /cache ext4 noatime,nosuid,nodev wait,check
'''

class ContractTest(unittest.TestCase):
    def test_exact_default(self):
        self.assertEqual(compare(BASE, BASE, {}), [])

    def test_selected_types_and_preserved_flags(self):
        candidate = BASE.replace('/system ext4 ro,barrier=1 wait,check', '/system erofs ro wait').replace('/data ext4 noatime,nosuid,nodev,data=ordered', '/data f2fs noatime,nosuid,nodev')
        self.assertEqual(compare(BASE, candidate, {'/system': 'erofs', '/data': 'f2fs'}), [])

    def test_verified_system_standalone_flag(self):
        path = '/dev/block/platform/soc.0/f9824900.sdhci/by-name/'
        baseline = (path + 'system /system ext4 ro,barrier=1,inode_readahead_blks=8 '
                    'wait,verify=' + path + 'metadata,first_stage_mount\n')
        candidate = (path + 'system /system erofs ro wait,verify,first_stage_mount\n')
        self.assertEqual(compare(baseline, candidate, {'/system':'erofs'},
                                 verified_system_erofs=True), [])

    def test_verified_dual_standalone_flags(self):
        path = '/dev/block/platform/soc.0/f9824900.sdhci/by-name/'
        baseline = ''.join(path + name + ' /' + name +
                    ' ext4 ro,barrier=1,inode_readahead_blks=8 '
                    'wait,verify=' + path + 'metadata,first_stage_mount\n'
                    for name in ('system', 'vendor'))
        baseline += path + 'userdata /data ext4 noatime wait,check\n'
        candidate = baseline.replace('ext4 ro,barrier=1,inode_readahead_blks=8', 'erofs ro')
        candidate = candidate.replace('verify=' + path + 'metadata', 'verify')
        self.assertEqual(compare(baseline, candidate, {'/system':'erofs', '/vendor':'erofs'},
                                 verified_system_vendor_erofs=True), [])

    def test_data_errors_panic_removed(self):
        baseline = '/dev/block/userdata /data ext4 noatime,nosuid,nodev,errors=panic wait,check\n'
        candidate = '/dev/block/userdata /data f2fs noatime,nosuid,nodev wait,check\n'
        self.assertEqual(compare(baseline, candidate, {'/data':'f2fs'}), [])

    def test_reject_untargeted_changes(self):
        self.assertTrue(compare(BASE, BASE.replace('/cache ext4', '/cache f2fs'), {}))
        self.assertTrue(compare(BASE, BASE.replace('/dev/block/system', '/dev/block/other'), {}))

    def test_reject_encryption_or_verity_drift(self):
        self.assertTrue(compare(BASE, BASE.replace('/data ext4','/data f2fs').replace('forcefdeorfbe=/dev/block/metadata','defaults'), {'/data':'f2fs'}))
        self.assertTrue(compare(BASE, BASE.replace('/vendor ext4','/vendor erofs').replace(',verify=/dev/block/metadata',''), {'/vendor':'erofs'}))

    def test_reject_writable_system(self):
        self.assertTrue(compare(BASE, BASE.replace('/system ext4 ro','/system erofs rw'), {'/system':'erofs'}))

    def test_reject_duplicate_and_unapproved_profile(self):
        self.assertTrue(compare(BASE, BASE+BASE.splitlines()[0]+'\n', {}))
        self.assertTrue(compare(BASE, BASE, {'/data':'erofs'}))

if __name__ == '__main__': unittest.main()
