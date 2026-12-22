# Clark camera files for TALKMAN_CAMERA_FAMILY := clark, installed by
# camera-clark/extract/extract-all.sh as vendor/msft/talkman-camera-clark/. Makefiles only; the
# proprietary files are collected from the user's own sources into proprietary/.
# One Clark lineage-17.1 32-bit mm-camera stack, with matching custom dependencies.
# The four camera XML destinations are installed by camera-clark/Android.mk.
# Non-camera libraries of the 19.1 fragment (thermal, perfd, qmi, diag, adsprpc, gsl, fastcv)
# are left to the pinned vendor/msft/talkman project.
# mot_imx230 is present in Clark sensor_modules; no imx230 alias is necessary.
PRODUCT_COPY_FILES += \
    vendor/msft/talkman-camera-clark/proprietary/vendor/bin/mm-qcamera-daemon:$(TARGET_COPY_OUT_VENDOR)/bin/mm-qcamera-daemon \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libAisAdapter.so:$(TARGET_COPY_OUT_VENDOR)/lib/libAisAdapter.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libAlAisLib.so:$(TARGET_COPY_OUT_VENDOR)/lib/libAlAisLib.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libAlAisTune.so:$(TARGET_COPY_OUT_VENDOR)/lib/libAlAisTune.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libAlAisWrap.so:$(TARGET_COPY_OUT_VENDOR)/lib/libAlAisWrap.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libOpenCL.so:$(TARGET_COPY_OUT_VENDOR)/lib/libOpenCL.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libSonyIMX230PdafLibrary.so:$(TARGET_COPY_OUT_VENDOR)/lib/libSonyIMX230PdafLibrary.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libactuator_mot_lc898212xd.so:$(TARGET_COPY_OUT_VENDOR)/lib/libactuator_mot_lc898212xd.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libactuator_mot_lc898212xd_camcorder.so:$(TARGET_COPY_OUT_VENDOR)/lib/libactuator_mot_lc898212xd_camcorder.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libactuator_mot_lc898212xd_camera.so:$(TARGET_COPY_OUT_VENDOR)/lib/libactuator_mot_lc898212xd_camera.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libchromatix_mot_imx230_common.so:$(TARGET_COPY_OUT_VENDOR)/lib/libchromatix_mot_imx230_common.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libchromatix_mot_imx230_common_ihdr.so:$(TARGET_COPY_OUT_VENDOR)/lib/libchromatix_mot_imx230_common_ihdr.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libchromatix_mot_imx230_postproc.so:$(TARGET_COPY_OUT_VENDOR)/lib/libchromatix_mot_imx230_postproc.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libfastcvadsp_stub.so:$(TARGET_COPY_OUT_VENDOR)/lib/libfastcvadsp_stub.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libflash_sky81296.so:$(TARGET_COPY_OUT_VENDOR)/lib/libflash_sky81296.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libjpegdhw.so:$(TARGET_COPY_OUT_VENDOR)/lib/libjpegdhw.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libjpegdmahw.so:$(TARGET_COPY_OUT_VENDOR)/lib/libjpegdmahw.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libjpegehw.so:$(TARGET_COPY_OUT_VENDOR)/lib/libjpegehw.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libllvd_smore.so:$(TARGET_COPY_OUT_VENDOR)/lib/libllvd_smore.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmbs.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmbs.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera2_c2d_module.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera2_c2d_module.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera2_cpp_module.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera2_cpp_module.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera2_frame_algorithm.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera2_frame_algorithm.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera2_iface_modules.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera2_iface_modules.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera2_imglib_modules.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera2_imglib_modules.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera2_is.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera2_is.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera2_isp_modules.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera2_isp_modules.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera2_pp_buf_mgr.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera2_pp_buf_mgr.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera2_pproc_modules.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera2_pproc_modules.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera2_q3a_core.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera2_q3a_core.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera2_sensor_debug.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera2_sensor_debug.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera2_sensor_modules.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera2_sensor_modules.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera2_stats_algorithm.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera2_stats_algorithm.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera2_stats_modules.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera2_stats_modules.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera2_vpe_module.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera2_vpe_module.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera2_wnr_module.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera2_wnr_module.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_cac2_lib.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_cac2_lib.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_chromaflash_lib.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_chromaflash_lib.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_eeprom_util.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_eeprom_util.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_eztune_module.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_eztune_module.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_faceproc.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_faceproc.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_hdr_gb_lib.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_hdr_gb_lib.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_imglib.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_imglib.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_isp_abf44.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_isp_abf44.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_isp_bcc44.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_isp_bcc44.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_isp_be_stats44.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_isp_be_stats44.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_isp_bf_scale_stats44.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_isp_bf_scale_stats44.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_isp_bf_stats44.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_isp_bf_stats44.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_isp_bg_stats44.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_isp_bg_stats44.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_isp_bhist_stats44.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_isp_bhist_stats44.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_isp_bpc44.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_isp_bpc44.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_isp_chroma_enhan40.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_isp_chroma_enhan40.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_isp_chroma_suppress40.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_isp_chroma_suppress40.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_isp_clamp_encoder40.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_isp_clamp_encoder40.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_isp_clamp_video40.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_isp_clamp_video40.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_isp_clamp_viewfinder40.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_isp_clamp_viewfinder40.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_isp_clf44.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_isp_clf44.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_isp_color_correct40.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_isp_color_correct40.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_isp_color_xform_encoder40.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_isp_color_xform_encoder40.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_isp_color_xform_viewfinder40.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_isp_color_xform_viewfinder40.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_isp_cs_stats44.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_isp_cs_stats44.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_isp_demosaic44.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_isp_demosaic44.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_isp_demux40.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_isp_demux40.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_isp_fovcrop_encoder40.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_isp_fovcrop_encoder40.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_isp_fovcrop_viewfinder40.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_isp_fovcrop_viewfinder40.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_isp_gamma44.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_isp_gamma44.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_isp_ihist_stats44.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_isp_ihist_stats44.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_isp_linearization40.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_isp_linearization40.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_isp_ltm44.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_isp_ltm44.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_isp_luma_adaptation40.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_isp_luma_adaptation40.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_isp_mce40.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_isp_mce40.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_isp_mesh_rolloff44.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_isp_mesh_rolloff44.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_isp_rs_stats44.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_isp_rs_stats44.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_isp_scaler_encoder44.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_isp_scaler_encoder44.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_isp_scaler_viewfinder44.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_isp_scaler_viewfinder44.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_isp_sce40.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_isp_sce40.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_isp_sub_module.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_isp_sub_module.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_isp_wb40.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_isp_wb40.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_llvd.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_llvd.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_mot_imx230.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_mot_imx230_clark.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_optizoom_lib.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_optizoom_lib.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_pdaf.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_pdaf.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_pdaf_v3.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_pdaf_v3.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_pdafcamif.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_pdafcamif.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_ppbase_module.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_ppbase_module.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_sony_imx230_eeprom.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_sony_imx230_eeprom.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_stillmore_lib.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_stillmore_lib.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_tintless_algo.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_tintless_algo.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_tintless_bg_pca_algo.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_tintless_bg_pca_algo.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_trueportrait_lib.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_trueportrait_lib.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_ubifocus_lib.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_ubifocus_lib.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_vpu_module.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_vpu_module.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmcamera_vstab_module.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera_vstab_module.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmjpeg.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmjpeg.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmqjpeg_codec.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmqjpeg_codec.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmmqjpegdma.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmmqjpegdma.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmot_lux_standardization.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmot_lux_standardization.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmot_sensorlistener.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmot_sensorlistener.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libmotocalibration.so:$(TARGET_COPY_OUT_VENDOR)/lib/libmotocalibration.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/liboemcamera.so:$(TARGET_COPY_OUT_VENDOR)/lib/liboemcamera.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libqomx_jpegdec.so:$(TARGET_COPY_OUT_VENDOR)/lib/libqomx_jpegdec.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libqomx_jpegenc.so:$(TARGET_COPY_OUT_VENDOR)/lib/libqomx_jpegenc.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libqomx_jpegenc_pipe.so:$(TARGET_COPY_OUT_VENDOR)/lib/libqomx_jpegenc_pipe.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libsensor1.so:$(TARGET_COPY_OUT_VENDOR)/lib/libsensor1.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libchromatix_ov5693_common.so:$(TARGET_COPY_OUT_VENDOR)/lib/libchromatix_ov5693_common.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/lib/libchromatix_ov5693_postproc.so:$(TARGET_COPY_OUT_VENDOR)/lib/libchromatix_ov5693_postproc.so \
    vendor/msft/talkman-camera-clark/proprietary/vendor/etc/camera/windows-iq-mapped.bin:$(TARGET_COPY_OUT_VENDOR)/etc/camera/windows-iq-mapped.bin \
    vendor/msft/talkman-camera-clark/proprietary/vendor/etc/camera/windows-rear.dcc:$(TARGET_COPY_OUT_VENDOR)/etc/camera/windows-rear.dcc \
    vendor/msft/talkman-camera-clark/proprietary/vendor/etc/camera/windows-front.dcc:$(TARGET_COPY_OUT_VENDOR)/etc/camera/windows-front.dcc \
    vendor/msft/talkman-camera-clark/proprietary/etc/camera/windows-crt-mapped.bin:$(TARGET_COPY_OUT_VENDOR)/etc/camera/windows-crt-mapped.bin \
    vendor/msft/talkman-camera-clark/proprietary/etc/camera/windows-icaros-mapped.bin:$(TARGET_COPY_OUT_VENDOR)/etc/camera/windows-icaros-mapped.bin \
    vendor/msft/talkman-camera-clark/proprietary/etc/camera/windows-factory-front.bin:$(TARGET_COPY_OUT_VENDOR)/etc/camera/windows-factory-front.bin \
    vendor/msft/talkman-camera-clark/proprietary/etc/camera/windows-factory-rear.bin:$(TARGET_COPY_OUT_VENDOR)/etc/camera/windows-factory-rear.bin \
    vendor/msft/talkman-camera-clark/proprietary/vendor/firmware/bu24210_dl_ds1_8x1_rev11_Trial_Mitsumi_ST-Karma.kar:$(TARGET_COPY_OUT_VENDOR)/firmware/bu24210_dl_ds1_8x1_rev11_Trial_Mitsumi_ST-Karma.kar \
    vendor/msft/talkman-camera-clark/proprietary/vendor/firmware/bu24210_dl_ds1_8x1_rev17_2_Trial_Mitsumi_ST-Karma.kar:$(TARGET_COPY_OUT_VENDOR)/firmware/bu24210_dl_ds1_8x1_rev17_2_Trial_Mitsumi_ST-Karma.kar \
    vendor/msft/talkman-camera-clark/proprietary/vendor/firmware/bu24210_dl_ds1_8x1_rev52_ES1.0_Mitsumi_ST-Mersu.kar:$(TARGET_COPY_OUT_VENDOR)/firmware/bu24210_dl_ds1_8x1_rev52_ES1.0_Mitsumi_ST-Mersu.kar \
    vendor/msft/talkman-camera-clark/proprietary/vendor/firmware/bu24214_Karma15_dl_ds1_8x1_rev3_Mitsumi-ST-Karma.kar:$(TARGET_COPY_OUT_VENDOR)/firmware/bu24214_Karma15_dl_ds1_8x1_rev3_Mitsumi-ST-Karma.kar

# Modules of vendor/msft/talkman-camera-clark/Android.mk. The CPP providers use the original
# vendor payload when their properties are off.
PRODUCT_PACKAGES += \
    libchromatix_mot_imx230_snapshot \
    libchromatix_mot_imx230_default_video \
    libchromatix_mot_imx230_video_4k \
    libchromatix_mot_imx230_hfr_120 \
    libchromatix_mot_imx230_snapshot_night \
    libchromatix_mot_imx230_video_ihdr \
    libchromatix_mot_imx230_video_ihdr_4k \
    libchromatix_ov5693_video \
    libchromatix_ov5693_snapshot \
    libchromatix_mot_imx230_cpp_fullres_vf \
    libchromatix_mot_imx230_cpp_hfr_120 \
    libchromatix_mot_imx230_cpp_liveshot \
    libchromatix_mot_imx230_cpp_liveshot_video_4k \
    libchromatix_mot_imx230_cpp_liveshot_video_ihdr \
    libchromatix_mot_imx230_cpp_liveshot_video_ihdr_4k \
    libchromatix_mot_imx230_cpp_snapshot \
    libchromatix_mot_imx230_cpp_snapshot_night \
    libchromatix_mot_imx230_cpp_video \
    libchromatix_mot_imx230_cpp_video_4k \
    libchromatix_mot_imx230_cpp_video_ihdr \
    libchromatix_mot_imx230_cpp_video_ihdr_4k \
    libchromatix_ov5693_cpp_liveshot \
    libchromatix_ov5693_cpp_preview \
    libchromatix_ov5693_cpp_snapshot \
    libchromatix_ov5693_cpp_video
