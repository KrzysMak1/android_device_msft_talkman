/*
 * Empty stand-in for libcityman_ds_target and libcityman_ril_init on talkman.
 *
 * init preloads both into rild, and the pinned vendor tree may link qmuxd and
 * netmgrd against libcityman_ds_target. The cityman library changes
 * ro.board.platform for those processes; the Lumia 950 is msm8992, which is
 * what lineage-19.1 ran with and no override. The cityman ril_init library only
 * skips the wait for the absent LG NV service, which costs boot time.
 */
void talkman_cityman_ril_stub(void) {}
