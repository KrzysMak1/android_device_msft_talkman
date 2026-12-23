/* B03 (re16.fnfstats): per-image stash setup of the FnF harness, next to the other stash inputs.
 * The caller has `image` (the frame's "Image" stash) and FN(). TALKMAN_ARC_FNF_STATS is only set by
 * talkman-icarosd for a flash/no-flash pair with a complete, fresh measurement; without it nothing is
 * set and Icaros keeps its -1 defaults. Like Windows (Write_InternalStatistics3A, Icaros 0x101e0188)
 * both frames carry all eight values; setter 0x100bfe0c is the int32 one. */
  {
   const char *fnf_env = getenv("TALKMAN_ARC_FNF_STATS");
   int32_t fnf_values[8];
   if (fnf_env && talkman_fnf_env_parse(fnf_env, fnf_values)) {
    static const char *const fnf_keys[8] = {
     "OPS.AEC.NF.P97Index", "OPS.AEC.NF.P90Index", "OPS.AEC.NF.Average", "OPS.AEC.NF.LuxLevel",
     "OPS.AEC.F.P97Index", "OPS.AEC.F.P90Index", "OPS.AEC.F.Average", "OPS.AEC.F.LuxLevel",
    };
    for (unsigned fnf_i = 0; fnf_i < 8; ++fnf_i)
     if (FN(f3, 0x100bfe0c)(image, (uintptr_t)fnf_keys[fnf_i], (uintptr_t)fnf_values[fnf_i])) return 141;
    __android_log_print(4, "TalkmanWindowsARC", "RE16_ARC_FNF_STATS set=8 %s", fnf_env);
   }
  }
