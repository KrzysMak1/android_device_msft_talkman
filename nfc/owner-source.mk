# Include independently from product selection and the module definition.
# Deliberately do not include Make code from the local input directory.
# MAKEFILE_LIST ends with this included file both in Kati and in GNU Make.
_talkman_pn547_local := $(dir $(lastword $(MAKEFILE_LIST)))src/owner-local
_talkman_pn547_abi := $(patsubst $(_talkman_pn547_local)/enable-%,%,\
    $(wildcard $(_talkman_pn547_local)/enable-32 $(_talkman_pn547_local)/enable-64))

ifneq ($(_talkman_pn547_abi),)
ifneq ($(words $(_talkman_pn547_abi)),1)
$(error Talkman PN547: choose just one of enable-32 or enable-64)
endif
# Check regular files without reading their contents. Do not follow a link to
# the tracked source or use that source as a fallback for an incomplete opt-in.
ifeq ($(shell test ! -L $(_talkman_pn547_local) && \
    test -f $(_talkman_pn547_local)/enable-$(_talkman_pn547_abi) && \
    test ! -L $(_talkman_pn547_local)/enable-$(_talkman_pn547_abi) && \
    test -f $(_talkman_pn547_local)/libpn547_fw.c && \
    test ! -L $(_talkman_pn547_local)/libpn547_fw.c && echo yes),)
$(error Talkman PN547: opt-in requires a local regular source and marker, not links)
endif
endif
