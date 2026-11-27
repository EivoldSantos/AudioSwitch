// Força o linker a puxar hwaccels e encoders de hardware do FFmpeg estático (MSVC /OPT:REF).
extern "C" {
extern const char ff_h264_d3d11va2_hwaccel;
extern const char ff_hevc_d3d11va2_hwaccel;
extern const char ff_vp9_d3d11va2_hwaccel;
extern const char ff_mpeg2_d3d11va2_hwaccel;
extern const char ff_vc1_d3d11va2_hwaccel;
extern const char ff_wmv3_d3d11va2_hwaccel;
extern const char ff_h264_nvenc_encoder;
extern const char ff_h264_mf_encoder;
extern const char ff_h264_amf_encoder;
extern const char ff_vf_scale_d3d11;
}

volatile const void *audioswitch_keep_hw[] = {
    &ff_h264_d3d11va2_hwaccel, &ff_hevc_d3d11va2_hwaccel, &ff_vp9_d3d11va2_hwaccel, &ff_mpeg2_d3d11va2_hwaccel,
    &ff_vc1_d3d11va2_hwaccel,  &ff_wmv3_d3d11va2_hwaccel,  &ff_h264_nvenc_encoder,    &ff_h264_mf_encoder,
    &ff_h264_amf_encoder,      &ff_vf_scale_d3d11};
