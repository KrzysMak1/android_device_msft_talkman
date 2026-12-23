# Include from both product selection and the sensors module. Off by default.
_talkman_als_variant := stock
ifeq ($(strip $(TALKMAN_ALS_NOMINAL)),true)
_talkman_als_variant := nominal
else ifneq ($(strip $(TALKMAN_ALS_NOMINAL)),)
ifneq ($(strip $(TALKMAN_ALS_NOMINAL)),false)
$(error TALKMAN_ALS_NOMINAL must be unset, false or true)
endif
endif
