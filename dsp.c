/**
 * @file dsp.c
 * @brief RT-safe Post-Cloud Space (Modulated Ping-Pong Delay + FDN Hall Reverb)
 *        and Layer C/D Overlay DSP (Soft Rain, Ocean Waves, Bell/Bowl, Custom Sample).
 */

#include "internal.h"
#include <math.h>
#include <stdlib.h>

static inline float fx_allpass_tick(PsFXAllpass *ap, float in, float g) {
    float bo = ap->buf[ap->idx];
    float out = -in * g + bo;
    ap->buf[ap->idx] = ps_flush_denormal(in + bo * g);
    if (++ap->idx >= ap->len) {
        ap->idx = 0;
    }
    return out;
}

static inline float fx_read_dly_linear(const float *buf, uint32_t w_idx, float dly_samples) {
    float rp = (float)w_idx - dly_samples;
    if (rp < 0.0f) {
        rp += (float)PS_FX_DLY_MAX;
    }
    uint32_t i0 = ((uint32_t)rp) & PS_FX_DLY_MASK;
    uint32_t i1 = (i0 + 1u) & PS_FX_DLY_MASK;
    float frac = rp - floorf(rp);
    return buf[i0] + frac * (buf[i1] - buf[i0]);
}

void ps_fx_configure_lengths(PsFXDSP *fx, double sample_rate) {
    static const int AP_L_48K[PS_FX_AP_STAGES] = {211, 379};
    static const int AP_R_48K[PS_FX_AP_STAGES] = {241, 419};
    static const int FDN_48K[PS_FX_FDN_CH] = {2477, 3313, 4219, 5233};
    static const int DIS_AP_L_48K[PS_FX_AP_STAGES] = {317, 523};
    static const int DIS_AP_R_48K[PS_FX_AP_STAGES] = {353, 571};
    static const int DIS_FDN_48K[PS_FX_FDN_CH] = {3571, 4637, 5813, 6997};

    double scale = sample_rate / 48000.0;
    for (int i = 0; i < PS_FX_AP_STAGES; i++) {
        int ll = (int)llround((double)AP_L_48K[i] * scale);
        int lr = (int)llround((double)AP_R_48K[i] * scale);
        int dl = (int)llround((double)DIS_AP_L_48K[i] * scale);
        int dr = (int)llround((double)DIS_AP_R_48K[i] * scale);
        ll = (ll < 32) ? 32 : ((ll >= PS_FX_AP_MAX) ? (PS_FX_AP_MAX - 1) : ll);
        lr = (lr < 32) ? 32 : ((lr >= PS_FX_AP_MAX) ? (PS_FX_AP_MAX - 1) : lr);
        dl = (dl < 32) ? 32 : ((dl >= PS_FX_AP_MAX) ? (PS_FX_AP_MAX - 1) : dl);
        dr = (dr < 32) ? 32 : ((dr >= PS_FX_AP_MAX) ? (PS_FX_AP_MAX - 1) : dr);
        fx->ap_l[i].len = ll;
        fx->ap_r[i].len = lr;
        fx->dis_ap_l[i].len = dl;
        fx->dis_ap_r[i].len = dr;
        if (fx->ap_l[i].idx >= ll) {
            fx->ap_l[i].idx = 0;
        }
        if (fx->ap_r[i].idx >= lr) {
            fx->ap_r[i].idx = 0;
        }
        if (fx->dis_ap_l[i].idx >= dl) {
            fx->dis_ap_l[i].idx = 0;
        }
        if (fx->dis_ap_r[i].idx >= dr) {
            fx->dis_ap_r[i].idx = 0;
        }
    }
    for (int c = 0; c < PS_FX_FDN_CH; c++) {
        int fl = (int)llround((double)FDN_48K[c] * scale);
        int df = (int)llround((double)DIS_FDN_48K[c] * scale);
        fl = (fl < 128) ? 128 : ((fl >= PS_FX_FDN_MAX) ? (PS_FX_FDN_MAX - 1) : fl);
        df = (df < 128) ? 128 : ((df >= PS_FX_FDN_MAX) ? (PS_FX_FDN_MAX - 1) : df);
        fx->fdn_len[c] = fl;
        fx->dis_len[c] = df;
        if (fx->fdn_idx[c] >= fl) {
            fx->fdn_idx[c] = 0;
        }
        if (fx->dis_idx[c] >= df) {
            fx->dis_idx[c] = 0;
        }
    }
    fx->last_sr = sample_rate;
}

void ps_fx_prepare_block(PsFXBlockCfg *cfg, double sample_rate, int fx_target, float rev_mix, float rev_decay, float dly_mix, float dly_ms, float dly_fb,
                         float space_tone, float d_tone_hz) {
    double inv_sr = 1.0 / sample_rate;
    float st = ps_clampf(space_tone, 0.0f, 1.0f);
    cfg->fx_target = fx_target;
    cfg->rev_mix = rev_mix;
    cfg->dly_mix = dly_mix;
    cfg->fx_dry_g = 1.0f - ((rev_mix > dly_mix) ? rev_mix : dly_mix);
    cfg->dly_fb = dly_fb;
    cfg->fdn_fb = 0.58f + (0.38f * rev_decay);
    cfg->fdn_lp_c = ps_clampf(0.18f + 0.80f * st, 0.12f, 0.98f);
    cfg->rev_hpf_r = expf((float)(-PS_TWO_PI * 110.0 * inv_sr));
    cfg->dis_hpf_r = expf((float)(-PS_TWO_PI * 85.0 * inv_sr));
    cfg->d_tone_c = (d_tone_hz >= 13950.0f) ? 1.0f : (1.0f - expf((float)(-PS_TWO_PI * (double)ps_clampf(d_tone_hz, 400.0f, 14000.0f) * inv_sr)));
    cfg->target_dly = ps_clampf((float)((double)dly_ms * 0.001 * sample_rate), 128.0f, (float)(PS_FX_DLY_MAX - 256u));
    cfg->dly_tc = 1.0f - expf((float)(-1.0 / (0.080 * sample_rate)));
    cfg->dly_lp_c = ps_clampf(0.33f + 0.75f * st, 0.18f, 0.98f);
    cfg->fx_mod_inc = 0.23 * inv_sr;
    cfg->fx_mod_depth = (float)(0.0022 * sample_rate);
}

/** @brief Runs one stereo sample through 1-pole HPF -> 2-stage allpass -> 4-ch damped Hadamard FDN (RT-safe). */
static inline void fx_fdn_tick(float in_l, float in_r, float hpf_r, float *hpf_xl, float *hpf_yl, float *hpf_xr, float *hpf_yr,
                               PsFXAllpass ap_l[PS_FX_AP_STAGES], PsFXAllpass ap_r[PS_FX_AP_STAGES], float ap_g0, float ap_g1,
                               float fdn_buf[PS_FX_FDN_CH][PS_FX_FDN_MAX], const int fdn_len[PS_FX_FDN_CH], int fdn_idx[PS_FX_FDN_CH],
                               float fdn_damp[PS_FX_FDN_CH], float lp_c, float fb, float inj_side, float inj_mid_pos, float inj_mid_neg, float *out_l,
                               float *out_r) {
    float hl = in_l - *hpf_xl + hpf_r * (*hpf_yl);
    *hpf_xl = in_l;
    *hpf_yl = ps_flush_denormal(hl);

    float hr = in_r - *hpf_xr + hpf_r * (*hpf_yr);
    *hpf_xr = in_r;
    *hpf_yr = ps_flush_denormal(hr);

    float dif_l = fx_allpass_tick(&ap_l[0], *hpf_yl, ap_g0);
    dif_l = fx_allpass_tick(&ap_l[1], dif_l, ap_g1);
    float dif_r = fx_allpass_tick(&ap_r[0], *hpf_yr, ap_g0);
    dif_r = fx_allpass_tick(&ap_r[1], dif_r, ap_g1);

    float d[PS_FX_FDN_CH];
    for (int c = 0; c < PS_FX_FDN_CH; c++) {
        float raw = fdn_buf[c][fdn_idx[c]];
        fdn_damp[c] = ps_flush_denormal(fdn_damp[c] + lp_c * (raw - fdn_damp[c]));
        d[c] = fdn_damp[c];
    }

    float h0 = 0.5f * (d[0] + d[1] + d[2] + d[3]);
    float h1 = 0.5f * (d[0] - d[1] + d[2] - d[3]);
    float h2 = 0.5f * (d[0] + d[1] - d[2] - d[3]);
    float h3 = 0.5f * (d[0] - d[1] - d[2] + d[3]);

    float mid = (dif_l + dif_r) * 0.5f;
    fdn_buf[0][fdn_idx[0]] = ps_flush_denormal(h0 * fb + dif_l * inj_side);
    fdn_buf[1][fdn_idx[1]] = ps_flush_denormal(h1 * fb + dif_r * inj_side);
    fdn_buf[2][fdn_idx[2]] = ps_flush_denormal(h2 * fb + mid * inj_mid_pos);
    fdn_buf[3][fdn_idx[3]] = ps_flush_denormal(h3 * fb - mid * inj_mid_neg);

    for (int c = 0; c < PS_FX_FDN_CH; c++) {
        if (++fdn_idx[c] >= fdn_len[c]) {
            fdn_idx[c] = 0;
        }
    }

    *out_l = d[0] + d[2];
    *out_r = d[1] + d[3];
}

void ps_fx_process_sample(PsFXDSP *fx, const PsFXBlockCfg *cfg, float fx_in_l, float fx_in_r, float bed_l, float bed_r, float cloop_l, float cloop_r,
                          float *out_wet_l, float *out_wet_r) {
    /* Modulated Stereo Ping-Pong Delay */
    fx->mod_phase += cfg->fx_mod_inc;
    if (fx->mod_phase >= 1.0) {
        fx->mod_phase -= 1.0;
    }
    double mrad = PS_TWO_PI * fx->mod_phase;
    fx->dly_smooth_samples += cfg->dly_tc * (cfg->target_dly - fx->dly_smooth_samples);
    float dly_l = ps_clampf(fx->dly_smooth_samples + cfg->fx_mod_depth * sinf((float)mrad), 32.0f, (float)(PS_FX_DLY_MAX - 4u));
    float dly_r = ps_clampf(fx->dly_smooth_samples + cfg->fx_mod_depth * cosf((float)mrad), 32.0f, (float)(PS_FX_DLY_MAX - 4u));

    float tap_l = fx_read_dly_linear(fx->dly_buf_l, fx->dly_write_idx, dly_l);
    float tap_r = fx_read_dly_linear(fx->dly_buf_r, fx->dly_write_idx, dly_r);

    fx->dly_lp_l = ps_flush_denormal(fx->dly_lp_l + cfg->dly_lp_c * (tap_l - fx->dly_lp_l));
    fx->dly_lp_r = ps_flush_denormal(fx->dly_lp_r + cfg->dly_lp_c * (tap_r - fx->dly_lp_r));

    float din_mono = (fx_in_l + fx_in_r) * 0.5f;
    fx->dly_buf_l[fx->dly_write_idx] = ps_flush_denormal(din_mono + fx->dly_lp_r * cfg->dly_fb);
    fx->dly_buf_r[fx->dly_write_idx] = ps_flush_denormal(fx->dly_lp_l * cfg->dly_fb);
    fx->dly_write_idx = (fx->dly_write_idx + 1u) & PS_FX_DLY_MASK;

    float dly_out_l = fx->dly_lp_l * cfg->dly_mix * 1.15f;
    float dly_out_r = fx->dly_lp_r * cfg->dly_mix * 1.15f;

    /* Stereo Hall Reverb (50% Delay cascade + subtle bed/loop room glue) */
    float rev_bed = (cfg->fx_target != 0) ? 0.18f : 0.0f;
    float rin_l = fx_in_l + dly_out_l * 0.50f + bed_l * rev_bed + cloop_l;
    float rin_r = fx_in_r + dly_out_r * 0.50f + bed_r * rev_bed + cloop_r;

    float rev_l = 0.0f, rev_r = 0.0f;
    fx_fdn_tick(rin_l, rin_r, cfg->rev_hpf_r, &fx->rev_hpf_xl, &fx->rev_hpf_yl, &fx->rev_hpf_xr, &fx->rev_hpf_yr, fx->ap_l, fx->ap_r, 0.55f, 0.52f, fx->fdn_buf,
                fx->fdn_len, fx->fdn_idx, fx->fdn_damp, cfg->fdn_lp_c, cfg->fdn_fb, 0.65f, 0.60f, 0.55f, &rev_l, &rev_r);

    *out_wet_l = dly_out_l + rev_l * 0.85f * cfg->rev_mix;
    *out_wet_r = dly_out_r + rev_r * 0.85f * cfg->rev_mix;
}

/** @brief Processes one stereo sample of Layer D accents through the Dissolve / Smear cloud (RT-safe). */
void ps_dissolve_process_sample(PsFXDSP *fx, float in_l, float in_r, float amount, float hpf_r, float *out_l, float *out_r) {
    float send = ps_clampf(amount, 0.0f, 1.0f);
    float dis_l = 0.0f, dis_r = 0.0f;
    fx_fdn_tick(in_l * send, in_r * send, hpf_r, &fx->dis_hpf_xl, &fx->dis_hpf_yl, &fx->dis_hpf_xr, &fx->dis_hpf_yr, fx->dis_ap_l, fx->dis_ap_r, 0.68f, 0.65f,
                fx->dis_buf, fx->dis_len, fx->dis_idx, fx->dis_damp, 0.36f, 0.935f, 0.55f, 0.50f, 0.45f, &dis_l, &dis_r);

    *out_l = dis_l * 0.72f;
    *out_r = dis_r * 0.72f;
}

/** @brief Generates one stereo sample of 3-pole approximated pink noise (RT-safe). */
static inline void fx_pink_noise_stereo(float pink_l[3], float pink_r[3], uint32_t *rng, float *out_l, float *out_r) {
    float wl = (float)(int32_t)ps_xorshift32(rng) * (1.0f / 2147483648.0f);
    float wr = (float)(int32_t)ps_xorshift32(rng) * (1.0f / 2147483648.0f);

    pink_l[0] = ps_flush_denormal(0.996f * pink_l[0] + wl * 0.029f);
    pink_l[1] = ps_flush_denormal(0.985f * pink_l[1] + wl * 0.032f);
    pink_l[2] = ps_flush_denormal(0.950f * pink_l[2] + wl * 0.048f);
    *out_l = pink_l[0] + pink_l[1] + pink_l[2] + wl * 0.025f;

    pink_r[0] = ps_flush_denormal(0.996f * pink_r[0] + wr * 0.029f);
    pink_r[1] = ps_flush_denormal(0.985f * pink_r[1] + wr * 0.032f);
    pink_r[2] = ps_flush_denormal(0.950f * pink_r[2] + wr * 0.048f);
    *out_r = pink_r[0] + pink_r[1] + pink_r[2] + wr * 0.025f;
}

/** @brief Renders one stereo sample of Soft Rain (1 = Drizzle, 2 = Warm Roof Patter) with slow organic swell (RT-safe). */
void ps_rain_process_sample(PsRainDSP *r, int variant, uint32_t *rng, double sr, float *out_l, float *out_r) {
    int roof = (variant == 2);
    float pl = 0.0f, pr = 0.0f;
    fx_pink_noise_stereo(r->pink_l, r->pink_r, rng, &pl, &pr);

    r->swell_ph_l += (1.0 / (roof ? 19.0 : 23.0)) / sr;
    if (r->swell_ph_l >= 1.0) {
        r->swell_ph_l -= 1.0;
    }
    r->swell_ph_r += (1.0 / (roof ? 25.0 : 29.0)) / sr;
    if (r->swell_ph_r >= 1.0) {
        r->swell_ph_r -= 1.0;
    }
    float sw_l = 0.55f + 0.45f * (0.5f + 0.5f * sinf((float)(PS_TWO_PI * r->swell_ph_l)));
    float sw_r = 0.55f + 0.45f * (0.5f + 0.5f * sinf((float)(PS_TWO_PI * r->swell_ph_r)));

    float lp_c = roof ? 0.115f : 0.22f;
    float hp_c = roof ? 0.972f : 0.91f;
    r->lp_l = ps_flush_denormal(r->lp_l + lp_c * (pl - r->lp_l));
    r->lp_r = ps_flush_denormal(r->lp_r + lp_c * (pr - r->lp_r));
    float bed_l = r->lp_l - r->hp_xl + hp_c * r->hp_yl;
    r->hp_xl = r->lp_l;
    r->hp_yl = ps_flush_denormal(bed_l);
    float bed_r = r->lp_r - r->hp_xr + hp_c * r->hp_yr;
    r->hp_xr = r->lp_r;
    r->hp_yr = ps_flush_denormal(bed_r);

    uint32_t dr = ps_xorshift32(rng);
    float sw_avg = 0.5f * (sw_l + sw_r);
    uint32_t rate = (uint32_t)((roof ? 88.0f : 44.0f) * sw_avg);
    if ((dr & 0xFFFFu) < rate) {
        float u_hz = (float)((dr >> 16) & 0xFFu) / 255.0f;
        float u_amp = (float)((dr >> 24) & 0x7Fu) / 127.0f;
        float hz = roof ? (480.0f + 1100.0f * u_hz) : (1800.0f + 3200.0f * u_hz);
        float w = (float)(PS_TWO_PI * (double)hz / sr);
        if (w > 0.72f) {
            w = 0.72f;
        }
        float amp = roof ? (0.20f + 0.24f * u_amp) : (0.16f + 0.24f * u_amp);
        if ((dr >> 31) & 1u) {
            r->drop_w_l = w;
            r->drop_s1_l += amp;
        } else {
            r->drop_w_r = w;
            r->drop_s1_r += amp;
        }
    }

    float damp = roof ? 0.985f : 0.982f;
    r->drop_s1_l = ps_flush_denormal((r->drop_s1_l - r->drop_w_l * r->drop_s2_l) * damp);
    r->drop_s2_l = ps_flush_denormal((r->drop_s2_l + r->drop_w_l * r->drop_s1_l) * damp);
    r->drop_s1_r = ps_flush_denormal((r->drop_s1_r - r->drop_w_r * r->drop_s2_r) * damp);
    r->drop_s2_r = ps_flush_denormal((r->drop_s2_r + r->drop_w_r * r->drop_s1_r) * damp);

    float bed_g = roof ? 0.13f : 0.18f;
    *out_l = r->hp_yl * bed_g * sw_l + (r->drop_s2_l + r->drop_s2_r * 0.20f) * sw_l;
    *out_r = r->hp_yr * bed_g * sw_r + (r->drop_s2_r + r->drop_s2_l * 0.20f) * sw_r;
}

/** @brief Renders one stereo sample of Ocean Waves (1 = Surf, 2 = Deep Swell with 2-pole sub filter, RT-safe). */
void ps_waves_process_sample(PsWavesDSP *w, int variant, uint32_t *rng, double sr, float *out_l, float *out_r) {
    int deep = (variant == 2);
    float pl = 0.0f, pr = 0.0f;
    fx_pink_noise_stereo(w->pink_l, w->pink_r, rng, &pl, &pr);

    w->wave_ph_l += (1.0 / (deep ? 16.5 : 11.5)) / sr;
    if (w->wave_ph_l >= 1.0) {
        w->wave_ph_l -= 1.0;
    }
    w->wave_ph_r += (1.0 / (deep ? 19.2 : 14.2)) / sr;
    if (w->wave_ph_r >= 1.0) {
        w->wave_ph_r -= 1.0;
    }

    double phl = w->wave_ph_l;
    double phr = w->wave_ph_r;
    float env_l = (phl < 0.35) ? (0.5f * (1.0f - cosf((float)(M_PI * phl / 0.35)))) : (0.5f * (1.0f + cosf((float)(M_PI * (phl - 0.35) / 0.65))));
    float env_r = (phr < 0.35) ? (0.5f * (1.0f - cosf((float)(M_PI * phr / 0.35)))) : (0.5f * (1.0f + cosf((float)(M_PI * (phr - 0.35) / 0.65))));

    float sub_c = deep ? 0.055f : 0.035f;
    w->wave_lp_l = ps_flush_denormal(w->wave_lp_l + sub_c * (pl - w->wave_lp_l));
    w->wave_lp_r = ps_flush_denormal(w->wave_lp_r + sub_c * (pr - w->wave_lp_r));
    w->wave_lp2_l = ps_flush_denormal(w->wave_lp2_l + sub_c * (w->wave_lp_l - w->wave_lp2_l));
    w->wave_lp2_r = ps_flush_denormal(w->wave_lp2_r + sub_c * (w->wave_lp_r - w->wave_lp2_r));

    float c_l = deep ? (0.035f + 0.16f * env_l * env_l) : (0.04f + 0.24f * env_l * env_l);
    float c_r = deep ? (0.035f + 0.16f * env_r * env_r) : (0.04f + 0.24f * env_r * env_r);
    w->lp_l = ps_flush_denormal(w->lp_l + c_l * (pl - w->lp_l));
    w->lp_r = ps_flush_denormal(w->lp_r + c_r * (pr - w->lp_r));

    float surf_l = w->lp_l - w->hp_xl + 0.985f * w->hp_yl;
    w->hp_xl = w->lp_l;
    w->hp_yl = ps_flush_denormal(surf_l);
    float surf_r = w->lp_r - w->hp_xr + 0.985f * w->hp_yr;
    w->hp_xr = w->lp_r;
    w->hp_yr = ps_flush_denormal(surf_r);

    if (deep) {
        float gl = 0.12f + 0.88f * env_l * env_l;
        float gr = 0.12f + 0.88f * env_r * env_r;
        float crest_l = env_l * env_l;
        float crest_r = env_r * env_r;
        *out_l = w->wave_lp2_l * 1.10f * gl + w->hp_yl * 0.22f * crest_l;
        *out_r = w->wave_lp2_r * 1.10f * gr + w->hp_yr * 0.22f * crest_r;
    } else {
        float gl = 0.22f + 0.78f * env_l;
        float gr = 0.22f + 0.78f * env_r;
        *out_l = w->wave_lp_l * 0.34f * gl + w->hp_yl * 0.27f * env_l;
        *out_r = w->wave_lp_r * 0.34f * gr + w->hp_yr * 0.27f * env_r;
    }
}

/** @brief Renders one stereo sample of Running Creek (1 = Forest Creek, 2 = Mountain Brook, RT-safe). */
void ps_creek_process_sample(PsCreekDSP *c, int variant, uint32_t *rng, double sr, float *out_l, float *out_r) {
    int brook = (variant == 2);
    float pl = 0.0f, pr = 0.0f;
    fx_pink_noise_stereo(c->pink_l, c->pink_r, rng, &pl, &pr);

    c->flow_ph_l += (1.0 / (brook ? 3.9 : 5.8)) / sr;
    if (c->flow_ph_l >= 1.0) {
        c->flow_ph_l -= 1.0;
    }
    c->flow_ph_r += (1.0 / (brook ? 5.1 : 7.3)) / sr;
    if (c->flow_ph_r >= 1.0) {
        c->flow_ph_r -= 1.0;
    }
    c->swell_ph += (1.0 / 23.0) / sr;
    if (c->swell_ph >= 1.0) {
        c->swell_ph -= 1.0;
    }
    float creek_sw = 0.58f + 0.42f * (0.5f + 0.5f * sinf((float)(PS_TWO_PI * c->swell_ph)));
    float mod_l = 0.5f + 0.5f * sinf((float)(PS_TWO_PI * c->flow_ph_l));
    float mod_r = 0.5f + 0.5f * sinf((float)(PS_TWO_PI * c->flow_ph_r));

    float f_lo = brook ? 0.085f : 0.055f;
    float f_mod = brook ? 0.065f : 0.045f;
    c->lp_l = ps_flush_denormal(c->lp_l + (f_lo + f_mod * mod_l) * (pl - c->lp_l));
    c->lp_r = ps_flush_denormal(c->lp_r + (f_lo + f_mod * mod_r) * (pr - c->lp_r));

    float hp_c = brook ? 0.965f : 0.985f;
    float flow_l = c->lp_l - c->hp_xl + hp_c * c->hp_yl;
    c->hp_xl = c->lp_l;
    c->hp_yl = ps_flush_denormal(flow_l);
    float flow_r = c->lp_r - c->hp_xr + hp_c * c->hp_yr;
    c->hp_xr = c->lp_r;
    c->hp_yr = ps_flush_denormal(flow_r);

    uint32_t dr = ps_xorshift32(rng);
    uint32_t rate = brook ? 78u : 52u;
    if ((dr & 0xFFFFu) < rate) {
        int b = c->next_bubble;
        c->next_bubble = (b + 1) % PS_CREEK_BUBBLES;
        float u_hz = (float)((dr >> 16) & 0xFFu) / 255.0f;
        float u_amp = (float)((dr >> 24) & 0x7Fu) / 127.0f;
        uint32_t dr2 = ps_xorshift32(rng);
        float u_pan = (float)(dr2 & 0xFFu) / 255.0f;
        float u_dec = (float)((dr2 >> 8) & 0xFFu) / 255.0f;

        float hz = brook ? (520.0f + 1230.0f * u_hz) : (320.0f + 830.0f * u_hz);
        float w = (float)(PS_TWO_PI * (double)hz / sr);
        c->b_w[b] = w;
        c->b_w_inc[b] = w * ((brook ? 0.44f : 0.34f) / ((brook ? 0.032f : 0.042f) * (float)sr));
        c->b_damp[b] = ps_clampf(1.0f - (float)(48000.0 / sr) * ((brook ? 0.0020f : 0.0014f) + 0.0032f * u_dec), 0.95f, 0.9995f);
        c->b_s1[b] = (brook ? 0.12f : 0.11f) + (brook ? 0.18f : 0.16f) * u_amp;
        c->b_s2[b] = 0.0f;
        c->b_pan_l[b] = 0.25f + 0.75f * (1.0f - u_pan);
        c->b_pan_r[b] = 0.25f + 0.75f * u_pan;
    }

    float bub_l = 0.0f, bub_r = 0.0f;
    for (int b = 0; b < PS_CREEK_BUBBLES; b++) {
        if (c->b_w[b] <= 0.0f) {
            continue;
        }
        float w = c->b_w[b];
        float d = c->b_damp[b];
        float s1 = ps_flush_denormal((c->b_s1[b] - w * c->b_s2[b]) * d);
        float s2 = ps_flush_denormal((c->b_s2[b] + w * s1) * d);
        c->b_s1[b] = s1;
        c->b_s2[b] = s2;
        w += c->b_w_inc[b];
        if (w > 0.50f) {
            w = 0.50f;
        }
        c->b_w[b] = w;
        bub_l += s2 * c->b_pan_l[b];
        bub_r += s2 * c->b_pan_r[b];
    }

    float bg_lo = brook ? 0.09f : 0.13f;
    float bg_mod = brook ? 0.06f : 0.07f;
    *out_l = (c->hp_yl * (bg_lo + bg_mod * mod_l) + bub_l) * creek_sw;
    *out_r = (c->hp_yr * (bg_lo + bg_mod * mod_r) + bub_r) * creek_sw;
}

/** @brief Estimates clip tempo (BPM) and downbeat phase offset via onset autocorrelation (off-RT; sets 0.0 if non-rhythmic). */
void ps_detect_clip_tempo(const float *sl, const float *sr_buf, uint64_t frames, double sr, double *out_bpm, double *out_offset_sec) {
    if (out_bpm) {
        *out_bpm = 0.0;
    }
    if (out_offset_sec) {
        *out_offset_sec = 0.0;
    }
    if (!sl || !sr_buf || frames < 64 || sr < 8000.0) {
        return;
    }

    double dur = (double)frames / sr;
    if (dur < 2.0 || dur > 180.0) {
        return;
    }

    uint64_t hop = (uint64_t)llround(0.010 * sr);
    if (hop < 16) {
        hop = 16;
    }
    int n_frames = (int)(frames / hop);
    if (n_frames < 180) {
        return;
    }
    if (n_frames > 18000) {
        n_frames = 18000;
    }
    double hop_sec = (double)hop / sr;

    float *rms = (float *)calloc((size_t)n_frames, sizeof(float));
    float *onset = (float *)calloc((size_t)n_frames, sizeof(float));
    if (!rms || !onset) {
        free(rms);
        free(onset);
        return;
    }

    double mean_rms = 0.0;
    for (int i = 0; i < n_frames; i++) {
        uint64_t base = (uint64_t)i * hop;
        double sum_sq = 0.0;
        for (uint64_t k = 0; k < hop; k++) {
            float m = 0.5f * (sl[base + k] + sr_buf[base + k]);
            sum_sq += (double)m * (double)m;
        }
        float r = (float)sqrt(sum_sq / (double)hop);
        rms[i] = r;
        mean_rms += (double)r;
    }
    mean_rms /= (double)n_frames;
    if (mean_rms < 1e-4) {
        free(rms);
        free(onset);
        return;
    }

    double inv_scale = 10.0 / mean_rms;
    for (int i = 1; i < n_frames; i++) {
        double cur = log1p((double)rms[i] * inv_scale);
        double prv = log1p((double)rms[i - 1] * inv_scale);
        double diff = cur - prv;
        onset[i] = (diff > 0.0) ? (float)diff : 0.0f;
    }

    /* Local adaptive threshold (+/- 150 ms) suppresses slow swells, sirens, and steady noise */
    double onset_sq_sum = 0.0;
    const int win_r = 15;
    for (int i = 0; i < n_frames; i++) {
        int lo = (i > win_r) ? (i - win_r) : 0;
        int hi = (i + win_r < n_frames) ? (i + win_r) : (n_frames - 1);
        double avg = 0.0;
        for (int j = lo; j <= hi; j++) {
            avg += (double)onset[j];
        }
        avg /= (double)(hi - lo + 1);
        double v = (double)onset[i] - avg * 1.15;
        rms[i] = (v > 0.0) ? (float)v : 0.0f;
        onset_sq_sum += (double)rms[i] * (double)rms[i];
    }
    if (onset_sq_sum < 1e-3) {
        free(rms);
        free(onset);
        return;
    }

    int min_lag = (int)floor((60.0 / 145.0) / hop_sec);
    int max_lag = (int)ceil((60.0 / 52.0) / hop_sec);
    if (min_lag < 20) {
        min_lag = 20;
    }
    if (max_lag > n_frames / 2 - 2) {
        max_lag = n_frames / 2 - 2;
    }
    if (max_lag <= min_lag) {
        free(rms);
        free(onset);
        return;
    }

    double best_score = 0.0;
    double best_raw_r = 0.0;
    int best_lag = -1;
    double sum_r = 0.0;
    int cnt_r = 0;

    for (int lag = min_lag; lag <= max_lag; lag++) {
        int n = n_frames - lag;
        double corr = 0.0;
        for (int i = 0; i < n; i++) {
            corr += (double)rms[i] * (double)rms[i + lag];
        }
        double r1 = corr / onset_sq_sum;
        double r = r1;
        if (lag * 2 < n_frames - 4) {
            int n2 = n_frames - lag * 2;
            double corr2 = 0.0;
            for (int i = 0; i < n2; i++) {
                corr2 += (double)rms[i] * (double)rms[i + lag * 2];
            }
            r = 0.65 * r1 + 0.35 * (corr2 / onset_sq_sum);
        }
        sum_r += r;
        cnt_r++;

        double cand_bpm = 60.0 / ((double)lag * hop_sec);
        double prior = 1.0 - 0.12 * fabs(log2(cand_bpm / 90.0));
        double score = r * ((prior > 0.7) ? prior : 0.7);
        if (score > best_score) {
            best_score = score;
            best_raw_r = r;
            best_lag = lag;
        }
    }

    double mean_r = (cnt_r > 0) ? (sum_r / (double)cnt_r) : 1.0;
    double contrast = (mean_r > 1e-6) ? (best_raw_r / mean_r) : 0.0;
    if (best_lag < 0 || best_raw_r < 0.20 || contrast < 2.1) {
        free(rms);
        free(onset);
        return;
    }

    double bpm = 60.0 / ((double)best_lag * hop_sec);

    /* Snap loopable clips (2..40 s) to exact bar-aligned beat counts for zero-drift wrapping */
    if (dur >= 2.0 && dur <= 40.0) {
        static const int BAR_BEATS[6] = {4, 8, 12, 16, 24, 32};
        double best_err = 0.045;
        double snapped = bpm;
        for (int i = 0; i < 6; i++) {
            double cb = 60.0 * (double)BAR_BEATS[i] / dur;
            if (cb < 52.0 || cb > 145.0) {
                continue;
            }
            double err = fabs(cb - bpm) / bpm;
            if (err < best_err) {
                best_err = err;
                snapped = cb;
            }
        }
        bpm = snapped;
    }

    /* Fold rectified onset envelope modulo beat period to locate downbeat attack phase */
    double period_f = (60.0 / bpm) / hop_sec;
    int p_bins = (int)llround(period_f);
    double off_sec = 0.0;
    if (p_bins >= 16 && p_bins <= 200) {
        double bins[200];
        for (int b = 0; b < p_bins; b++) {
            bins[b] = 0.0;
        }
        for (int i = 0; i < n_frames; i++) {
            int b = (int)floor(fmod((double)i, period_f));
            if (b >= 0 && b < p_bins) {
                bins[b] += (double)rms[i];
            }
        }
        double best_b = -1.0;
        int best_bi = 0;
        for (int b = 0; b < p_bins; b++) {
            double sm = bins[(b + p_bins - 1) % p_bins] * 0.25 + bins[b] * 0.50 + bins[(b + 1) % p_bins] * 0.25;
            if (sm > best_b) {
                best_b = sm;
                best_bi = b;
            }
        }
        off_sec = (double)best_bi * hop_sec;
    }

    free(rms);
    free(onset);
    if (out_bpm) {
        *out_bpm = bpm;
    }
    if (out_offset_sec) {
        *out_offset_sec = off_sec;
    }
}

/** @brief Resolves effective Rhythm BPM and applied synced ratio (-1, 0, +1) from mode, nudge, sync state, and base BPM (RT-safe). */
double ps_cymbal_resolve_bpm(int variant, int nudge, int sync_ratio, int phase_locked, double base_bpm, int *out_eff_ratio) {
    int eff_ratio = 0;
    if (phase_locked && base_bpm > 0.0) {
        double auto_bpm = (variant != 3 && base_bpm < 68.0) ? (base_bpm * 2.0) : base_bpm;
        double bpm = auto_bpm;
        if (sync_ratio < 0) {
            if (auto_bpm * 0.5 >= 30.0) {
                bpm = auto_bpm * 0.5;
                eff_ratio = -1;
            }
        } else if (sync_ratio > 0) {
            if (auto_bpm * 2.0 <= 240.0) {
                bpm = auto_bpm * 2.0;
                eff_ratio = 1;
            }
        }
        if (out_eff_ratio) {
            *out_eff_ratio = eff_ratio;
        }
        return bpm;
    }

    int n = (nudge < -16) ? -16 : ((nudge > 16) ? 16 : nudge);
    double bpm = (base_bpm > 0.0) ? base_bpm : ps_cymbal_default_bpm(variant);
    if (base_bpm > 0.0 && variant != 3 && bpm < 68.0) {
        bpm *= 2.0;
    }
    bpm *= pow(1.05, (double)n);
    if (bpm < 30.0) {
        bpm = 30.0;
    }
    if (bpm > 240.0) {
        bpm = 240.0;
    }
    if (out_eff_ratio) {
        *out_eff_ratio = 0;
    }
    return bpm;
}

/** @brief Renders one stereo sample of tempo-synced Rhythm bed (1 = Ride, 2 = Hi-Hat, 3 = Shaker, 4 = Groove, 5 = Pulse, RT-safe). */
void ps_cymbal_process_sample(PsCymbalDSP *c, int variant, int randomize, double target_bpm, int phase_locked, double ext_beat_phase, float mix_level,
                              uint32_t *rng, double sr, float *out_l, float *out_r) {
    static const double RIDE_HZ[PS_CYM_OSCS] = {613.0, 977.0, 1429.0, 2113.0, 3049.0, 4157.0};
    static const double HAT_HZ[PS_CYM_OSCS] = {1321.0, 2087.0, 2953.0, 4219.0, 5641.0, 7127.0};
    int var = (variant >= 1 && variant <= 5) ? variant : 1;
    if (var != c->last_variant) {
        c->last_variant = var;
        c->last_step = -1;
        c->bar_count = 0;
        c->soft_bars = 0;
        c->flurry_bar = 0;
        c->dyn_gain = 1.0f;
        c->env_main = 0.0f;
        c->env_stick = 0.0f;
        c->env_chick = 0.0f;
        c->env_kick = 0.0f;
        c->kick_p_env = 0.0f;
        c->env_snare = 0.0f;
        c->env_sn_body = 0.0f;
        c->shk_atk = 1.0f;
    }

    float mix_g = 1.0f;
    if (mix_level >= 0.0f) {
        float mc = (mix_level > c->mix_env) ? (1.0f - expf((float)(-1.0 / (0.35 * sr)))) : (1.0f - expf((float)(-1.0 / (1.40 * sr))));
        c->mix_env = ps_flush_denormal(c->mix_env + mc * (mix_level - c->mix_env));
        mix_g = ps_clampf(0.45f + (c->mix_env / 0.14f) * 0.55f, 0.45f, 1.0f);
    } else {
        c->mix_env = 1.0f;
    }

    float target_dyn = mix_g * ((c->soft_bars > 0) ? 0.62f : 1.0f);
    if (c->dyn_gain <= 0.0f) {
        c->dyn_gain = target_dyn;
    } else {
        float dc = 1.0f - expf((float)(-1.0 / (0.45 * sr)));
        c->dyn_gain += dc * (target_dyn - c->dyn_gain);
    }

    double def_bpm = ps_cymbal_default_bpm(var);
    double tgt = (target_bpm >= 30.0 && target_bpm <= 240.0) ? target_bpm : def_bpm;
    if (c->cur_bpm < 20.0) {
        c->cur_bpm = tgt;
    }
    double bpm_a = 1.0 - exp(-1.0 / (0.25 * sr));
    c->cur_bpm += bpm_a * (tgt - c->cur_bpm);

    double bar_ph;
    if (phase_locked) {
        bar_ph = fmod(ext_beat_phase, 4.0);
        if (bar_ph < 0.0) {
            bar_ph += 4.0;
        }
        c->beat_phase = bar_ph;
    } else {
        c->drift_ph += (1.0 / 38.0) / sr;
        if (c->drift_ph >= 1.0) {
            c->drift_ph -= 1.0;
        }
        double drift_mod = 1.0 + (randomize ? 0.030 : 0.018) * sin(PS_TWO_PI * c->drift_ph);
        c->beat_phase += ((c->cur_bpm * drift_mod) / 60.0) / sr;
        if (c->beat_phase >= 4.0) {
            c->beat_phase -= 4.0;
        }
        bar_ph = c->beat_phase;
    }

    int step = ((int)floor(bar_ph * 4.0)) & 15;
    if (step != c->last_step) {
        int bar_wrapped = (c->last_step >= 0 && step < c->last_step);
        c->last_step = step;

        if (bar_wrapped) {
            c->bar_count++;
            if (c->soft_bars > 0) {
                c->soft_bars--;
            } else {
                int period = randomize ? (7 + (int)(ps_xorshift32(rng) % 4u)) : 8;
                if (c->bar_count >= 6 && (c->bar_count % period) == 0) {
                    c->soft_bars = (randomize && (ps_xorshift32(rng) & 1u) != 0u) ? 2 : 1;
                }
            }
            c->flurry_bar = (c->soft_bars == 0 && (c->bar_count % 4) == 3) ? 1 : 0;
        }

        float vel = 0.0f;
        float dec_sec = 0.045f;
        float stick_v = 0.0f;
        float chick_v = 0.0f;
        float kick_v = 0.0f;
        float snare_v = 0.0f;

        if (var == 1) {
            /* Dark Jazz Ride: warm bronze body + foot chick on beats 2 & 4 + bar-4 flurry */
            if (c->flurry_bar && step >= 8) {
                static const float RF_VEL[8] = {0.72f, 0.0f, 0.48f, 0.40f, 0.66f, 0.42f, 0.56f, 0.70f};
                static const float RF_DEC[8] = {0.36f, 0.0f, 0.20f, 0.16f, 0.28f, 0.16f, 0.22f, 0.30f};
                vel = RF_VEL[step - 8];
                dec_sec = RF_DEC[step - 8];
            } else {
                static const float RIDE_VEL[16] = {0.82f, 0.0f, 0.0f, 0.0f, 0.60f, 0.0f, 0.0f, 0.44f, 0.74f, 0.0f, 0.0f, 0.0f, 0.58f, 0.0f, 0.0f, 0.40f};
                static const float RIDE_DEC[16] = {0.52f, 0.0f, 0.0f, 0.0f, 0.34f, 0.0f, 0.0f, 0.22f, 0.48f, 0.0f, 0.0f, 0.0f, 0.32f, 0.0f, 0.0f, 0.20f};
                vel = RIDE_VEL[step];
                dec_sec = RIDE_DEC[step];
            }
            stick_v = vel * 0.42f;
            if (step == 4 || step == 12) {
                chick_v = 0.42f;
            }
        } else if (var == 2) {
            /* Hi-Hat: silky 8ths + ghost 16ths + half-open lift on &4 + bar-4 double-time push */
            if (c->flurry_bar && step >= 8) {
                static const float HF_VEL[8] = {0.74f, 0.34f, 0.52f, 0.38f, 0.78f, 0.42f, 0.64f, 0.52f};
                static const float HF_DEC[8] = {0.040f, 0.024f, 0.032f, 0.026f, 0.042f, 0.028f, 0.055f, 0.036f};
                vel = HF_VEL[step - 8];
                dec_sec = HF_DEC[step - 8];
            } else {
                static const float HAT_VEL[16] = {0.84f, 0.0f, 0.46f, 0.18f, 0.70f, 0.0f, 0.42f, 0.0f, 0.78f, 0.0f, 0.46f, 0.18f, 0.68f, 0.0f, 0.58f, 0.0f};
                static const float HAT_DEC[16] = {0.044f, 0.0f, 0.032f, 0.022f, 0.042f, 0.0f, 0.030f, 0.0f,
                                                  0.044f, 0.0f, 0.032f, 0.022f, 0.040f, 0.0f, 0.190f, 0.0f};
                vel = HAT_VEL[step];
                dec_sec = HAT_DEC[step];
                if (randomize && (step == 3 || step == 11) && (ps_xorshift32(rng) & 3u) == 0u) {
                    vel = 0.0f;
                }
            }
        } else if (var == 3) {
            /* Shaker: crisp forward-back bursts with clean gaps + bar-4 16th-note push */
            if (c->flurry_bar && step >= 8) {
                static const float SF_VEL[8] = {0.68f, 0.36f, 0.56f, 0.42f, 0.76f, 0.46f, 0.64f, 0.54f};
                static const float SF_DEC[8] = {0.052f, 0.034f, 0.046f, 0.036f, 0.054f, 0.038f, 0.050f, 0.042f};
                vel = SF_VEL[step - 8];
                dec_sec = SF_DEC[step - 8];
            } else {
                static const float SHK_VEL[16] = {0.82f, 0.0f, 0.42f, 0.24f, 0.72f, 0.0f, 0.40f, 0.0f, 0.78f, 0.0f, 0.44f, 0.24f, 0.70f, 0.0f, 0.48f, 0.28f};
                static const float SHK_DEC[16] = {0.068f, 0.0f, 0.048f, 0.034f, 0.062f, 0.0f, 0.046f, 0.0f,
                                                  0.066f, 0.0f, 0.048f, 0.034f, 0.060f, 0.0f, 0.050f, 0.036f};
                vel = SHK_VEL[step];
                dec_sec = SHK_DEC[step];
                if (randomize && (step == 3 || step == 11) && (ps_xorshift32(rng) & 3u) == 0u) {
                    vel = 0.0f;
                }
            }
        } else if (var == 4) {
            /* Mode 4 (Groove): spacey 2-bar half-time kick-snare-hat pocket (101 BPM default) */
            int bar2 = c->bar_count & 1;
            if (c->flurry_bar && step >= 8) {
                static const float GF_VEL[8] = {0.62f, 0.28f, 0.44f, 0.30f, 0.64f, 0.34f, 0.54f, 0.44f};
                static const float GF_DEC[8] = {0.038f, 0.022f, 0.030f, 0.024f, 0.040f, 0.026f, 0.065f, 0.034f};
                vel = GF_VEL[step - 8];
                dec_sec = GF_DEC[step - 8];
            } else {
                static const float GH_VEL[16] = {0.66f, 0.0f, 0.36f, 0.16f, 0.56f, 0.0f, 0.34f, 0.0f, 0.62f, 0.0f, 0.36f, 0.16f, 0.54f, 0.0f, 0.48f, 0.0f};
                static const float GH_DEC[16] = {0.040f, 0.0f, 0.028f, 0.020f, 0.038f, 0.0f, 0.028f, 0.0f,
                                                 0.040f, 0.0f, 0.028f, 0.020f, 0.036f, 0.0f, 0.160f, 0.0f};
                vel = GH_VEL[step];
                dec_sec = GH_DEC[step];
            }
            if (bar2 == 0) {
                if (step == 0) {
                    kick_v = 0.90f;
                } else if (step == 6) {
                    kick_v = 0.44f;
                } else if (step == 14) {
                    kick_v = 0.58f;
                }
                if (step == 8) {
                    snare_v = 0.74f;
                } else if (step == 15) {
                    snare_v = 0.22f;
                }
            } else {
                if (step == 0) {
                    kick_v = 0.86f;
                } else if (step == 10) {
                    kick_v = 0.54f;
                } else if (step == 15 && (!randomize || (ps_xorshift32(rng) & 1u) != 0u)) {
                    kick_v = 0.36f;
                }
                if (step == 8) {
                    snare_v = 0.72f;
                } else if (step == 11) {
                    snare_v = 0.20f;
                } else if (c->flurry_bar && step == 14) {
                    snare_v = 0.44f;
                }
            }
        } else {
            /* Mode 5 (Pulse): 111 111   1123 cymbal-hat cluster + accented turnaround (110 BPM default) */
            int bar2 = c->bar_count & 1;
            static const float PL_VEL[16] = {0.78f, 0.50f, 0.58f, 0.0f, 0.72f, 0.48f, 0.56f, 0.0f, 0.0f, 0.0f, 0.54f, 0.58f, 0.68f, 0.38f, 0.0f, 0.0f};
            static const float PL_DEC[16] = {0.065f, 0.045f, 0.050f, 0.0f,   0.060f, 0.042f, 0.095f, 0.0f,
                                             0.0f,   0.0f,   0.044f, 0.048f, 0.085f, 0.068f, 0.0f,   0.0f};
            vel = PL_VEL[step];
            dec_sec = PL_DEC[step];
            if (c->flurry_bar) {
                if (step == 14) {
                    vel = 0.40f;
                    dec_sec = 0.036f;
                } else if (step == 15) {
                    vel = 0.48f;
                    dec_sec = 0.042f;
                    snare_v = 0.26f;
                }
            }
            if (step == 0) {
                kick_v = 0.84f;
            } else if (bar2 == 0 && step == 4) {
                kick_v = 0.40f;
            } else if (bar2 == 1 && step == 6 && (!randomize || (ps_xorshift32(rng) & 3u) != 0u)) {
                kick_v = 0.38f;
            } else if (bar2 == 1 && step == 15 && (!randomize || (ps_xorshift32(rng) & 1u) != 0u)) {
                kick_v = 0.34f;
            }
            if (step == 12) {
                chick_v = 0.62f;
                snare_v = 0.48f;
            } else if (step == 13) {
                chick_v = 0.22f;
                snare_v = 0.26f;
            }
        }

        if (vel > 0.0f) {
            if (randomize) {
                float jit = 0.86f + 0.28f * ((float)(ps_xorshift32(rng) & 0xFFu) / 255.0f);
                vel *= jit;
            }
            if (((var == 2 || var == 4 || var == 5) && step == 0) || var == 3) {
                c->env_main = vel;
                if (var == 3) {
                    c->shk_atk = 0.0f;
                }
            } else if (vel > c->env_main) {
                c->env_main = vel;
            } else {
                c->env_main = ps_clampf(c->env_main + vel * 0.40f, 0.0f, 1.10f);
            }
            c->dec_main = expf(-1.0f / (dec_sec * (float)sr));

            if (stick_v > 0.0f) {
                c->env_stick = stick_v;
                c->dec_stick = expf(-1.0f / (0.0045f * (float)sr));
                c->stick_ph = 0.0;
            }
            float base_pan = (var == 1) ? 0.22f : ((var == 2) ? -0.18f : ((var == 3) ? 0.12f : ((var == 4) ? -0.16f : 0.14f)));
            float p_jit = (((float)(ps_xorshift32(rng) & 0xFFu) / 255.0f) - 0.5f) * 0.14f;
            float ang = (ps_clampf(base_pan + p_jit, -0.65f, 0.65f) + 1.0f) * 0.25f * (float)M_PI;
            c->hit_pan_l = cosf(ang);
            c->hit_pan_r = sinf(ang);
        }
        if (chick_v > 0.0f) {
            float ch_dec_sec = (var == 5) ? ((chick_v > 0.65f) ? 0.110f : 0.085f) : 0.028f;
            c->env_chick = chick_v;
            c->dec_chick = expf(-1.0f / (ch_dec_sec * (float)sr));
        }
        if (kick_v > 0.0f) {
            if (randomize) {
                kick_v *= 0.90f + 0.20f * ((float)(ps_xorshift32(rng) & 0xFFu) / 255.0f);
            }
            c->env_kick = kick_v;
            c->dec_kick = expf(-1.0f / (0.210f * (float)sr));
            c->kick_p_env = 1.0f;
            c->kick_p_dec = expf(-1.0f / (0.036f * (float)sr));
            c->kick_ph = 0.0;
        }
        if (snare_v > 0.0f) {
            if (randomize) {
                snare_v *= 0.88f + 0.24f * ((float)(ps_xorshift32(rng) & 0xFFu) / 255.0f);
            }
            c->env_snare = snare_v;
            c->dec_snare = expf(-1.0f / (((snare_v > 0.5f) ? 0.145f : 0.065f) * (float)sr));
            c->env_sn_body = snare_v * 0.65f;
            c->dec_sn_body = expf(-1.0f / (0.052f * (float)sr));
            c->sn_ph = 0.0;
        }
    }

    float nl = (float)(int32_t)ps_xorshift32(rng) * (1.0f / 2147483648.0f);
    float nr = (float)(int32_t)ps_xorshift32(rng) * (1.0f / 2147483648.0f);
    float raw_l = nl;
    float raw_r = nr;

    if (var != 3) {
        const double *freqs = (var == 1) ? RIDE_HZ : HAT_HZ;
        float s[PS_CYM_OSCS];
        for (int k = 0; k < PS_CYM_OSCS; k++) {
            s[k] = sinf((float)(PS_TWO_PI * c->osc_ph[k]));
            c->osc_ph[k] += freqs[k] / sr;
            if (c->osc_ph[k] >= 1.0) {
                c->osc_ph[k] -= 1.0;
            }
        }
        float p0 = s[0] * s[1];
        float p1 = s[2] * s[3];
        float p2 = s[4] * s[5];
        float metal_l = 0.42f * p0 + 0.34f * p1 + 0.24f * p2;
        float metal_r = 0.26f * p0 + 0.38f * p1 + 0.36f * p2;
        float m_mix = (var == 1) ? 0.50f : ((var == 5) ? 0.44f : 0.38f);
        raw_l = metal_l * m_mix + nl * (1.0f - m_mix);
        raw_r = metal_r * m_mix + nr * (1.0f - m_mix);
    }

    double hp_hz = (var == 1) ? 1600.0 : ((var == 3) ? 3200.0 : ((var == 5) ? 3800.0 : 4400.0));
    double lp_hz = (var == 1) ? 7200.0 : ((var == 3) ? 9200.0 : ((var == 5) ? 11200.0 : 10500.0));
    float hp_r = expf((float)(-PS_TWO_PI * hp_hz / sr));
    float lp_c = 1.0f - expf((float)(-PS_TWO_PI * lp_hz / sr));

    float h1l = raw_l - c->hp1_xl + hp_r * c->hp1_yl;
    c->hp1_xl = raw_l;
    c->hp1_yl = ps_flush_denormal(h1l);
    float h2l = c->hp1_yl - c->hp2_xl + hp_r * c->hp2_yl;
    c->hp2_xl = c->hp1_yl;
    c->hp2_yl = ps_flush_denormal(h2l);

    float h1r = raw_r - c->hp1_xr + hp_r * c->hp1_yr;
    c->hp1_xr = raw_r;
    c->hp1_yr = ps_flush_denormal(h1r);
    float h2r = c->hp1_yr - c->hp2_xr + hp_r * c->hp2_yr;
    c->hp2_xr = c->hp1_yr;
    c->hp2_yr = ps_flush_denormal(h2r);

    c->lp_l = ps_flush_denormal(c->lp_l + lp_c * (c->hp2_yl - c->lp_l));
    c->lp_r = ps_flush_denormal(c->lp_r + lp_c * (c->hp2_yr - c->lp_r));

    float stick = 0.0f;
    if (c->env_stick > 1e-5f) {
        stick = sinf((float)(PS_TWO_PI * c->stick_ph)) * c->env_stick * 0.22f;
        c->stick_ph += 1050.0 / sr;
        if (c->stick_ph >= 1.0) {
            c->stick_ph -= 1.0;
        }
        c->env_stick = ps_flush_denormal(c->env_stick * c->dec_stick);
    }

    float chick_l = 0.0f, chick_r = 0.0f;
    if (c->env_chick > 1e-5f) {
        double ch_hz = (var == 5) ? 3400.0 : 4800.0;
        float ch_g = (var == 5) ? 0.34f : 0.24f;
        float ch_r = expf((float)(-PS_TWO_PI * ch_hz / sr));
        float chl = nl - c->ch_hp_xl + ch_r * c->ch_hp_yl;
        c->ch_hp_xl = nl;
        c->ch_hp_yl = ps_flush_denormal(chl);
        float chr = nr - c->ch_hp_xr + ch_r * c->ch_hp_yr;
        c->ch_hp_xr = nr;
        c->ch_hp_yr = ps_flush_denormal(chr);
        chick_l = c->ch_hp_yl * c->env_chick * ch_g * 0.85f;
        chick_r = c->ch_hp_yr * c->env_chick * ch_g * 0.55f;
        c->env_chick = ps_flush_denormal(c->env_chick * c->dec_chick);
    }

    float kick_s = 0.0f;
    if (c->env_kick > 1e-5f) {
        double khz = 48.0 + 88.0 * (double)c->kick_p_env;
        float ks = sinf((float)(PS_TWO_PI * c->kick_ph)) * c->env_kick;
        kick_s = tanhf(ks * 1.15f) * 0.42f;
        c->kick_ph += khz / sr;
        if (c->kick_ph >= 1.0) {
            c->kick_ph -= 1.0;
        }
        c->env_kick = ps_flush_denormal(c->env_kick * c->dec_kick);
        c->kick_p_env = ps_flush_denormal(c->kick_p_env * c->kick_p_dec);
    }

    float sn_l = 0.0f, sn_r = 0.0f;
    if (c->env_snare > 1e-5f || c->env_sn_body > 1e-5f) {
        float shp_r = expf((float)(-PS_TWO_PI * 950.0 / sr));
        float slp_c = 1.0f - expf((float)(-PS_TWO_PI * 4600.0 / sr));
        float shl = nl - c->sn_hp_xl + shp_r * c->sn_hp_yl;
        c->sn_hp_xl = nl;
        c->sn_hp_yl = ps_flush_denormal(shl);
        float shr = nr - c->sn_hp_xr + shp_r * c->sn_hp_yr;
        c->sn_hp_xr = nr;
        c->sn_hp_yr = ps_flush_denormal(shr);
        c->sn_lp_l = ps_flush_denormal(c->sn_lp_l + slp_c * (c->sn_hp_yl - c->sn_lp_l));
        c->sn_lp_r = ps_flush_denormal(c->sn_lp_r + slp_c * (c->sn_hp_yr - c->sn_lp_r));

        float body = 0.0f;
        if (c->env_sn_body > 1e-5f) {
            body = sinf((float)(PS_TWO_PI * c->sn_ph)) * c->env_sn_body * 0.18f;
            c->sn_ph += 182.0 / sr;
            if (c->sn_ph >= 1.0) {
                c->sn_ph -= 1.0;
            }
            c->env_sn_body = ps_flush_denormal(c->env_sn_body * c->dec_sn_body);
        }
        sn_l = c->sn_lp_l * c->env_snare * 0.34f + body;
        sn_r = c->sn_lp_r * c->env_snare * 0.34f + body;
        c->env_snare = ps_flush_denormal(c->env_snare * c->dec_snare);
    }

    float pl = (c->hit_pan_l > 0.0f) ? c->hit_pan_l : 0.707f;
    float pr = (c->hit_pan_r > 0.0f) ? c->hit_pan_r : 0.707f;
    float ol = 0.0f, or_v = 0.0f;

    if (var == 3) {
        if (c->shk_atk < 1.0f) {
            c->shk_atk += 1.0f / (float)(0.008 * sr);
            if (c->shk_atk > 1.0f) {
                c->shk_atk = 1.0f;
            }
        }
        float senv = c->env_main * c->shk_atk;
        ol = c->lp_l * senv * 0.42f * pl;
        or_v = c->lp_r * senv * 0.42f * pr;
    } else if (var == 1) {
        ol = (c->lp_l * c->env_main * 0.34f + stick) * pl + chick_l;
        or_v = (c->lp_r * c->env_main * 0.34f + stick) * pr + chick_r;
    } else if (var == 4) {
        ol = c->lp_l * c->env_main * 0.28f * pl + kick_s + sn_l;
        or_v = c->lp_r * c->env_main * 0.28f * pr + kick_s + sn_r;
    } else if (var == 5) {
        ol = c->lp_l * c->env_main * 0.32f * pl + chick_l + kick_s * 0.78f + sn_l * 0.85f;
        or_v = c->lp_r * c->env_main * 0.32f * pr + chick_r + kick_s * 0.78f + sn_r * 0.85f;
    } else {
        ol = c->lp_l * c->env_main * 0.36f * pl;
        or_v = c->lp_r * c->env_main * 0.36f * pr;
    }

    c->env_main = ps_flush_denormal(c->env_main * c->dec_main);
    *out_l = ol * c->dyn_gain;
    *out_r = or_v * c->dyn_gain;
}

/** @brief Triggers a single independent Layer E voice (variants 1..3) with drift-locked consonance and calibrated trims (RT-safe). */
static void melodic_voice_trigger(PsMelVoiceDSP *vd, int voice_idx, int variant, int target_key, int scale_mode, int randomize, int drift_locked,
                                  int active_drift_semi, float ref_a_hz, float vel, uint32_t *rng, double sr) {
    static const double BELL_RATIOS[PS_LC_PARTIALS] = {1.0, 2.0, 3.0, 3.004, 4.006, 6.008};
    static const float BELL_AMPS[PS_LC_PARTIALS] = {0.40f, 0.23f, 0.14f, 0.10f, 0.065f, 0.035f};
    static const float BELL_TAUS[PS_LC_PARTIALS] = {3.2f, 2.1f, 1.35f, 0.90f, 0.50f, 0.28f};
    static const float TEMPLE_TAUS[PS_LC_PARTIALS] = {5.8f, 4.2f, 2.8f, 1.9f, 1.1f, 0.65f};
    static const double GLASS_RATIOS[PS_LC_PARTIALS] = {1.0, 2.0, 3.0, 4.006, 5.012, 6.020};
    static const float GLASS_AMPS[PS_LC_PARTIALS] = {0.38f, 0.20f, 0.12f, 0.08f, 0.045f, 0.025f};
    static const float GLASS_TAUS[PS_LC_PARTIALS] = {2.6f, 1.9f, 1.3f, 0.90f, 0.55f, 0.35f};

    static const double BOWL_RATIOS[PS_LC_PARTIALS] = {1.0, 1.0024, 2.0, 2.004, 3.0, 3.005};
    static const float BOWL_AMPS[PS_LC_PARTIALS] = {0.28f, 0.26f, 0.12f, 0.11f, 0.040f, 0.036f};
    static const float BOWL_TAUS[PS_LC_PARTIALS] = {5.6f, 5.3f, 3.5f, 3.2f, 1.6f, 1.5f};
    static const double CBOWL_RATIOS[PS_LC_PARTIALS] = {1.0, 1.0018, 1.500, 1.5025, 2.000, 2.003};
    static const float CBOWL_AMPS[PS_LC_PARTIALS] = {0.32f, 0.30f, 0.09f, 0.08f, 0.05f, 0.045f};
    static const float CBOWL_TAUS[PS_LC_PARTIALS] = {6.2f, 5.9f, 4.0f, 3.8f, 2.5f, 2.4f};
    static const float TBOWL_TAUS[PS_LC_PARTIALS] = {8.2f, 7.8f, 5.0f, 4.6f, 2.4f, 2.2f};

    static const double SPK_RATIOS[PS_LC_PARTIALS] = {1.0, 1.003, 2.0, 2.004, 3.0, 4.0};
    static const float SPK_AMPS[PS_LC_PARTIALS] = {0.42f, 0.28f, 0.11f, 0.07f, 0.025f, 0.010f};
    static const float SPK_TAUS[PS_LC_PARTIALS] = {2.20f, 2.05f, 1.35f, 1.25f, 0.65f, 0.35f};
    static const float CHIME_TAUS[PS_LC_PARTIALS] = {2.4f, 1.8f, 1.25f, 0.80f, 0.45f, 0.26f};
    static const float DEW_AMPS[PS_LC_PARTIALS] = {0.48f, 0.16f, 0.06f, 0.025f, 0.010f, 0.005f};
    static const float DEW_TAUS[PS_LC_PARTIALS] = {1.15f, 0.70f, 0.40f, 0.24f, 0.15f, 0.10f};

    int var = (variant >= 1 && variant <= 3) ? variant : 1;

    if (voice_idx == PS_MEL_VOICE_THUNDER) {
        vd->th_active = 1;
        vd->th_variant = var;
        vd->th_time = 0.0;
        if (var == 2) {
            vd->th_dur = 6.5 + 3.5 * ((double)(ps_xorshift32(rng) & 0xFFFFu) / 65536.0);
            vd->th_vel = vel * 1.90f;
        } else if (var == 3) {
            vd->th_dur = 3.8 + 2.4 * ((double)(ps_xorshift32(rng) & 0xFFFFu) / 65536.0);
            vd->th_vel = vel * 1.30f;
        } else {
            vd->th_dur = 4.8 + 2.8 * ((double)(ps_xorshift32(rng) & 0xFFFFu) / 65536.0);
            vd->th_vel = vel * 1.35f;
        }
        vd->th_p1 = 0.09f + 0.06f * ((float)(ps_xorshift32(rng) & 0xFFu) / 255.0f);
        vd->th_p2 = 0.34f + 0.10f * ((float)(ps_xorshift32(rng) & 0xFFu) / 255.0f);
        vd->th_p3 = 0.64f + 0.12f * ((float)(ps_xorshift32(rng) & 0xFFu) / 255.0f);
        float pan = -0.45f + 0.90f * ((float)(ps_xorshift32(rng) & 0xFFFFu) / 65536.0f);
        float ang = (pan + 1.0f) * 0.25f * (float)M_PI;
        vd->th_pan_l = cosf(ang);
        vd->th_pan_r = sinf(ang);
        return;
    }

    if (scale_mode < 0 || scale_mode >= PS_SCALE_COUNT) {
        scale_mode = PS_SCALE_MINOR;
    }

    static const int CONS_STEPS[3] = {0, 7, 12};
    int cidx;
    if (randomize || voice_idx == PS_MEL_VOICE_SPARKLE) {
        cidx = (int)(ps_xorshift32(rng) % 3u);
    } else {
        cidx = vd->note_step % 3;
        vd->note_step = (vd->note_step + 1) % 3;
    }
    int base_semi = drift_locked ? active_drift_semi : 0;
    int cand = base_semi + CONS_STEPS[cidx];
    int rel_pc = ((cand % 12) + 12) % 12;
    if ((PS_SCALE_MASKS[scale_mode] & (1u << rel_pc)) == 0u) {
        cand = base_semi + ((cidx == 1) ? 12 : 0);
    }
    int semi = cand;

    const double *ratios = BELL_RATIOS;
    const float *amps = BELL_AMPS;
    const float *taus = BELL_TAUS;
    float voice_trim = 0.65f;
    float atk_sec = 0.006f;
    int midi = 60 + target_key + semi;

    if (voice_idx == PS_MEL_VOICE_BELL) {
        if (var == 1) {
            midi = 48 + target_key + semi;
            while (midi > 72) {
                midi -= 12;
            }
            while (midi < 52) {
                midi += 12;
            }
            taus = TEMPLE_TAUS;
            atk_sec = 0.025f;
            voice_trim = 0.72f;
        } else if (var == 3) {
            midi = 72 + target_key + semi;
            while (midi > 92) {
                midi -= 12;
            }
            while (midi < 72) {
                midi += 12;
            }
            ratios = GLASS_RATIOS;
            amps = GLASS_AMPS;
            taus = GLASS_TAUS;
            atk_sec = 0.004f;
            voice_trim = 0.58f;
        } else {
            while (midi > 84) {
                midi -= 12;
            }
            while (midi < 64) {
                midi += 12;
            }
        }
    } else if (voice_idx == PS_MEL_VOICE_BOWL) {
        ratios = BOWL_RATIOS;
        amps = BOWL_AMPS;
        taus = BOWL_TAUS;
        atk_sec = 0.220f;
        voice_trim = 0.90f;
        if (var == 1) {
            midi = 36 + target_key + semi;
            while (midi > 57) {
                midi -= 12;
            }
            while (midi < 43) {
                midi += 12;
            }
            taus = TBOWL_TAUS;
            atk_sec = 0.300f;
            voice_trim = 0.95f;
        } else if (var == 3) {
            midi = 60 + target_key + semi;
            while (midi > 76) {
                midi -= 12;
            }
            while (midi < 60) {
                midi += 12;
            }
            ratios = CBOWL_RATIOS;
            amps = CBOWL_AMPS;
            taus = CBOWL_TAUS;
            atk_sec = 0.280f;
            voice_trim = 0.80f;
        } else {
            midi = 48 + target_key + semi;
            while (midi > 69) {
                midi -= 12;
            }
            while (midi < 52) {
                midi += 12;
            }
        }
    } else {
        ratios = SPK_RATIOS;
        amps = SPK_AMPS;
        taus = SPK_TAUS;
        atk_sec = 0.032f;
        voice_trim = 0.62f;
        if (var == 2) {
            midi = 60 + target_key + semi;
            while (midi > 84) {
                midi -= 12;
            }
            while (midi < 67) {
                midi += 12;
            }
            ratios = GLASS_RATIOS;
            amps = DEW_AMPS;
            taus = DEW_TAUS;
            atk_sec = 0.012f;
            voice_trim = 0.68f;
        } else if (var == 3) {
            midi = 72 + target_key + semi + (((ps_xorshift32(rng) & 1u) != 0u) ? 12 : 0);
            while (midi > 92) {
                midi -= 12;
            }
            while (midi < 72) {
                midi += 12;
            }
            ratios = BELL_RATIOS;
            amps = BELL_AMPS;
            taus = CHIME_TAUS;
            atk_sec = 0.005f;
            voice_trim = 0.48f;
        } else {
            midi = 60 + target_key + semi;
            while (midi > 81) {
                midi -= 12;
            }
            while (midi < 64) {
                midi += 12;
            }
        }
    }

    double ref_a = (ref_a_hz >= 415.0f && ref_a_hz <= 466.0f) ? (double)ref_a_hz : 440.0;
    double f0 = ref_a * pow(2.0, ((double)midi - 69.0) / 12.0);
    float base_pan = (voice_idx == PS_MEL_VOICE_SPARKLE) ? (-0.75f + 1.50f * ((float)(ps_xorshift32(rng) & 0xFFFFu) / 65536.0f))
    : (-0.50f + 1.00f * ((float)(ps_xorshift32(rng) & 0xFFFFu) / 65536.0f));

    for (int k = 0; k < PS_LC_PARTIALS; k++) {
        double fk = f0 * ratios[k];
        if (fk >= 0.44 * sr) {
            vd->amp[k] = 0.0f;
            vd->inc[k] = 0.0;
            vd->dec[k] = 0.0f;
            continue;
        }
        vd->ph[k] = 0.0;
        vd->inc[k] = fk / sr;
        vd->amp[k] = amps[k] * vel * voice_trim;
        vd->dec[k] = expf(-1.0f / (taus[k] * (float)sr));

        float spread = ((k & 1) == 0) ? -0.24f : 0.24f;
        float pan = ps_clampf(base_pan + spread, -0.88f, 0.88f);
        float ang = (pan + 1.0f) * 0.25f * (float)M_PI;
        vd->pan_l[k] = cosf(ang);
        vd->pan_r[k] = sinf(ang);
    }

    vd->strike_env = 0.0f;
    vd->strike_rate = 1.0f / (atk_sec * (float)sr);
}

/** @brief Keeps Layer D spacing target synced when the slider moves or Randomize turns off (RT-safe). */
static inline float accent_sync_spacing(float spacing_sec, int randomize, float *last_spacing, int *last_rand, double *next_trig_sec) {
    float base_wait = ps_clampf(spacing_sec, 1.0f, 60.0f);
    if (*last_spacing <= 0.0f) {
        *last_spacing = base_wait;
        *last_rand = randomize;
    } else if (fabsf(base_wait - *last_spacing) > 0.01f || (!randomize && *last_rand)) {
        *last_spacing = base_wait;
        *last_rand = randomize;
        *next_trig_sec = (double)base_wait;
    } else {
        *last_rand = randomize;
    }
    return base_wait;
}

/** @brief Computes next Layer D spacing delay with optional +/-20% Randomize jitter (RT-safe). */
static inline double accent_next_wait(double base_sec, int randomize, uint32_t *rng) {
    if (!randomize) {
        return base_sec;
    }
    return base_sec * (0.80 + 0.40 * ((double)(ps_xorshift32(rng) & 0xFFFFu) / 65536.0));
}

/** @brief Computes next Layer D repeat delay with optional Randomize jitter (RT-safe). */
static inline double accent_next_rep(int randomize, uint32_t *rng) {
    return randomize ? (1.4 + 1.1 * ((double)(ps_xorshift32(rng) & 0xFFFFu) / 65536.0)) : 1.85;
}

/** @brief Renders one stereo sample of all 4 independent Layer E voices with drift-locked harmony and clash guard (RT-safe). */
void ps_melodic_process_sample(PsMelodicDSP *m, const PsMelVoiceCfg cfg[PS_MEL_VOICE_COUNT], int target_key, int scale_mode, int randomize, int any_drift_on,
                               int active_drift_semi, int allow_auto, float ref_a_hz, double *guard_sec, int *last_slot, uint32_t *rng, double sr,
                               float *out_dry_l, float *out_dry_r, float *out_rev_l, float *out_rev_r, float *out_fx_l, float *out_fx_r) {
    static const double INIT_STAGGER[PS_MEL_VOICE_COUNT] = {2.5, 8.5, 15.0, 5.5};
    double dt = 1.0 / sr;
    float dry_l = 0.0f, dry_r = 0.0f;
    float rev_l = 0.0f, rev_r = 0.0f;
    float fx_l = 0.0f, fx_r = 0.0f;

    for (int v = 0; v < PS_MEL_VOICE_COUNT; v++) {
        PsMelVoiceDSP *vd = &m->v[v];
        const PsMelVoiceCfg *vc = &cfg[v];
        int var = (vc->enabled >= 1 && vc->enabled <= 3) ? vc->enabled : 0;
        int en = (var > 0) ? 1 : 0;
        int trig_var = (var > 0) ? var : 1;
        int slot_id = v + 1;

        if (allow_auto && en != vd->last_enabled) {
            vd->last_enabled = en;
            vd->trig_timer = 0.0;
            vd->last_spacing = 0.0f;
            vd->last_rand = randomize;
            vd->note_step = 0;
            vd->rep_left = 0;
            vd->rep_timer = 0.0;
            vd->spk_left = 0;
            if (!en) {
                vd->next_trig_sec = 0.0;
                vd->th_active = 0;
                for (int k = 0; k < PS_LC_PARTIALS; k++) {
                    vd->amp[k] = 0.0f;
                }
            } else {
                float bw = ps_clampf(vc->spacing, 1.0f, 60.0f);
                double stag = INIT_STAGGER[v];
                vd->next_trig_sec = (stag < (double)bw) ? stag : (double)bw;
            }
        }

        int is_thunder = (v == PS_MEL_VOICE_THUNDER);
        int ringing = (vd->th_active || vd->spk_left > 0 || vd->rep_left > 0);
        if (!ringing && !is_thunder) {
            for (int k = 0; k < PS_LC_PARTIALS; k++) {
                if (vd->amp[k] > 1e-6f) {
                    ringing = 1;
                    break;
                }
            }
        }

        if (!(allow_auto && en) && !vc->manual_trig && !ringing) {
            continue;
        }

        float base_wait_f = vc->spacing;
        if (allow_auto && en) {
            base_wait_f = accent_sync_spacing(vc->spacing, randomize, &vd->last_spacing, &vd->last_rand, &vd->next_trig_sec);
            vd->trig_timer += dt;
        }

        int drift_only = (vc->on_drift && any_drift_on) ? 1 : 0;
        int cross_blocked = (*last_slot != slot_id && *guard_sec < PS_ACCENT_GUARD_SEC);
        int timer_fire = (allow_auto && en && !drift_only && !cross_blocked && vd->trig_timer >= vd->next_trig_sec);
        int drift_fire = (allow_auto && en && vc->drift_trig && !cross_blocked && vd->trig_timer >= 2.0);

        if (vc->manual_trig || drift_fire || timer_fire) {
            if (allow_auto && en) {
                vd->trig_timer = 0.0;
                vd->next_trig_sec = accent_next_wait((double)base_wait_f, randomize, rng);
            }

            int reps = (vc->repeats < 1) ? 1 : ((vc->repeats > 3) ? 3 : vc->repeats);
            vd->rep_left = is_thunder ? 0 : (reps - 1);
            vd->rep_timer = 0.0;
            vd->rep_vel = 0.68f;
            vd->rep_next_sec = accent_next_rep(randomize, rng);

            if (v == PS_MEL_VOICE_SPARKLE) {
                if (trig_var == 3) {
                    vd->spk_left = 2 + (int)(ps_xorshift32(rng) % 3u);
                    vd->spk_next_sec = 0.22 + 0.26 * ((double)(ps_xorshift32(rng) & 0xFFFFu) / 65536.0);
                } else if (trig_var == 2) {
                    vd->spk_left = 1 + (int)(ps_xorshift32(rng) % 2u);
                    vd->spk_next_sec = 0.30 + 0.30 * ((double)(ps_xorshift32(rng) & 0xFFFFu) / 65536.0);
                } else {
                    vd->spk_left = 1 + (int)(ps_xorshift32(rng) % 2u);
                    vd->spk_next_sec = 0.38 + 0.34 * ((double)(ps_xorshift32(rng) & 0xFFFFu) / 65536.0);
                }
                vd->spk_timer = 0.0;
            } else {
                vd->spk_left = 0;
            }

            melodic_voice_trigger(vd, v, trig_var, target_key, scale_mode, randomize, any_drift_on, active_drift_semi, ref_a_hz, 1.0f, rng, sr);
            *guard_sec = 0.0;
            *last_slot = slot_id;
        } else if (vd->spk_left > 0) {
            vd->spk_timer += dt;
            if (vd->spk_timer >= vd->spk_next_sec) {
                vd->spk_timer = 0.0;
                vd->spk_left--;
                float sv = 0.55f + 0.35f * ((float)(ps_xorshift32(rng) & 0xFFu) / 255.0f);
                if (trig_var == 3) {
                    vd->spk_next_sec = 0.22 + 0.28 * ((double)(ps_xorshift32(rng) & 0xFFFFu) / 65536.0);
                } else if (trig_var == 2) {
                    vd->spk_next_sec = 0.28 + 0.32 * ((double)(ps_xorshift32(rng) & 0xFFFFu) / 65536.0);
                } else {
                    vd->spk_next_sec = 0.36 + 0.36 * ((double)(ps_xorshift32(rng) & 0xFFFFu) / 65536.0);
                }
                melodic_voice_trigger(vd, PS_MEL_VOICE_SPARKLE, trig_var, target_key, scale_mode, randomize, any_drift_on, active_drift_semi, ref_a_hz, sv, rng,
                                      sr);
                *guard_sec = 0.0;
                *last_slot = slot_id;
            }
        } else if (vd->rep_left > 0) {
            vd->rep_timer += dt;
            if (vd->rep_timer >= vd->rep_next_sec) {
                vd->rep_timer = 0.0;
                vd->rep_left--;
                melodic_voice_trigger(vd, v, trig_var, target_key, scale_mode, randomize, any_drift_on, active_drift_semi, ref_a_hz, vd->rep_vel, rng, sr);
                vd->rep_vel *= 0.68f;
                vd->rep_next_sec = accent_next_rep(randomize, rng);
                if (!is_thunder) {
                    *guard_sec = 0.0;
                    *last_slot = slot_id;
                }
            }
        }

        float vl = 0.0f, vr = 0.0f;
        if (is_thunder) {
            if (vd->th_active) {
                vd->th_time += dt;
                if (vd->th_time >= vd->th_dur) {
                    vd->th_active = 0;
                } else {
                    float u = (float)(vd->th_time / vd->th_dur);
                    float nl = (float)(int32_t)ps_xorshift32(rng) * (1.0f / 2147483648.0f);
                    float nr = (float)(int32_t)ps_xorshift32(rng) * (1.0f / 2147483648.0f);
                    float env = 0.0f;
                    float c_cut = 0.014f;
                    float crack_l = 0.0f, crack_r = 0.0f;

                    if (vd->th_variant == 2) {
                        float wave = sinf((float)M_PI * u);
                        env = wave * wave * vd->th_vel;
                        c_cut = 0.009f + 0.014f * wave;
                    } else if (vd->th_variant == 3) {
                        float e_crack = expf(-(u * u) / 0.0009f);
                        float e1 = expf(-((u - 0.06f) * (u - 0.06f)) / 0.0040f);
                        float e2 = 0.65f * expf(-((u - vd->th_p2) * (u - vd->th_p2)) / 0.0180f);
                        float fade_end = (u > 0.78f) ? ((1.0f - u) / 0.22f) : 1.0f;
                        env = (e1 + e2) * fade_end * vd->th_vel;
                        c_cut = 0.018f + 0.065f * e1;
                        crack_l = nl * e_crack * 0.22f * vd->th_vel;
                        crack_r = nr * e_crack * 0.22f * vd->th_vel;
                    } else {
                        float e1 = expf(-((u - vd->th_p1) * (u - vd->th_p1)) / 0.0055f);
                        float e2 = 0.72f * expf(-((u - vd->th_p2) * (u - vd->th_p2)) / 0.0160f);
                        float e3 = 0.48f * expf(-((u - vd->th_p3) * (u - vd->th_p3)) / 0.0280f);
                        float fade_end = (u > 0.80f) ? ((1.0f - u) / 0.20f) : 1.0f;
                        env = (e1 + e2 + e3) * fade_end * vd->th_vel;
                        c_cut = 0.014f + 0.036f * e1;
                    }

                    vd->th_lp1_l = ps_flush_denormal(vd->th_lp1_l + c_cut * (nl - vd->th_lp1_l));
                    vd->th_lp2_l = ps_flush_denormal(vd->th_lp2_l + (c_cut * 1.4f) * (vd->th_lp1_l - vd->th_lp2_l));
                    vd->th_lp1_r = ps_flush_denormal(vd->th_lp1_r + c_cut * (nr - vd->th_lp1_r));
                    vd->th_lp2_r = ps_flush_denormal(vd->th_lp2_r + (c_cut * 1.4f) * (vd->th_lp1_r - vd->th_lp2_r));

                    vl = (vd->th_lp2_l * env * 3.8f + crack_l) * (0.65f + 0.35f * vd->th_pan_l);
                    vr = (vd->th_lp2_r * env * 3.8f + crack_r) * (0.65f + 0.35f * vd->th_pan_r);
                }
            }
        } else {
            if (vd->strike_env < 1.0f) {
                vd->strike_env += vd->strike_rate;
                if (vd->strike_env > 1.0f) {
                    vd->strike_env = 1.0f;
                }
            }
            for (int k = 0; k < PS_LC_PARTIALS; k++) {
                if (vd->amp[k] > 1e-6f) {
                    float s = sinf((float)(PS_TWO_PI * vd->ph[k])) * vd->amp[k] * vd->strike_env;
                    vl += s * vd->pan_l[k];
                    vr += s * vd->pan_r[k];
                    vd->ph[k] += vd->inc[k];
                    if (vd->ph[k] >= 1.0) {
                        vd->ph[k] -= 1.0;
                    }
                    vd->amp[k] = ps_flush_denormal(vd->amp[k] * vd->dec[k]);
                }
            }
        }

        vl *= vc->level;
        vr *= vc->level;
        if (vc->fx == 2) {
            fx_l += vl;
            fx_r += vr;
        } else if (vc->fx == 1) {
            rev_l += vl;
            rev_r += vr;
        } else {
            dry_l += vl;
            dry_r += vr;
        }
    }

    *out_dry_l = dry_l;
    *out_dry_r = dry_r;
    *out_rev_l = rev_l;
    *out_rev_r = rev_r;
    *out_fx_l = fx_l;
    *out_fx_r = fx_r;
}

/** @brief Renders one stereo sample of a Layer D custom sample slot with quiet-gap timing, strict Drift Midpoint trigger + Len cap, and 2-pole Wide expander
 * (RT-safe). */
void ps_custom_process_sample(PsCustomDSP *c, const float *sl, const float *sr_buf, uint64_t frames, uint64_t accent_frames, double src_sr, uint32_t gen,
                              int loop_mode, int wide, int on_drift, int any_drift_on, int drift_trig, float drift_len_sec, double pitch_ratio, int randomize,
                              float spacing_sec, int repeats, int manual_trig, int slot_id, double *guard_sec, int *last_slot, uint32_t *rng, double sr,
                              float *out_l, float *out_r) {
    if (!sl || !sr_buf || frames < 64) {
        *out_l = 0.0f;
        *out_r = 0.0f;
        return;
    }

    if (gen != c->last_gen || loop_mode != c->last_loop) {
        int accent_preload = (c->last_gen != 0u && !loop_mode && c->last_loop == 0);
        c->last_gen = gen;
        c->last_loop = loop_mode;
        c->loop_pos = 0.0;
        c->loop_fade = 0.0f;
        c->loop_wraps = 0u;
        c->wide_lp_l = 0.0f;
        c->wide_lp_r = 0.0f;
        c->wide_lp2_l = 0.0f;
        c->wide_lp2_r = 0.0f;
        c->rep_left = 0;
        c->rep_timer = 0.0;
        c->next_voice = 0;
        c->was_playing = 0;
        if (!accent_preload) {
            c->drift_pending = 0;
            c->accent_done = 0u;
            c->trig_timer = 0.0;
            c->next_trig_sec = (slot_id == 5) ? 12.0 : 6.0;
            c->last_spacing = 0.0f;
            c->last_rand = randomize;
        }
        for (int v = 0; v < PS_CUSTOM_VOICES; v++) {
            c->voices[v].active = 0;
            c->voices[v].pos = 0.0;
            c->voices[v].vel = 0.0f;
        }
    }

    double inc = (src_sr / sr) * pitch_ratio;
    float sig_l = 0.0f, sig_r = 0.0f;

    if (loop_mode) {
        float l_s = 0.0f, r_s = 0.0f;
        ps_read_src_interp(sl, sr_buf, frames, c->loop_pos, &l_s, &r_s);

        double xfade = 0.080 * src_sr;
        if (xfade > (double)frames * 0.25) {
            xfade = (double)frames * 0.25;
        }
        double rem = (double)frames - c->loop_pos;
        if (xfade > 1.0 && rem < xfade) {
            double wrap_p = xfade - rem;
            float wl_s = 0.0f, wr_s = 0.0f;
            ps_read_src_interp(sl, sr_buf, frames, wrap_p, &wl_s, &wr_s);
            double u = 1.0 - (rem / xfade);
            float g_out = cosf((float)(u * M_PI * 0.5));
            float g_in = sinf((float)(u * M_PI * 0.5));
            l_s = l_s * g_out + wl_s * g_in;
            r_s = r_s * g_out + wr_s * g_in;
        }
        c->loop_pos += inc;
        if (c->loop_pos >= (double)frames) {
            double loop_span = (double)frames - ((xfade > 1.0) ? xfade : 0.0);
            if (loop_span < 1.0) {
                loop_span = (double)frames;
            }
            c->loop_pos -= loop_span;
            c->loop_wraps++;
        }
        if (c->loop_fade < 1.0f) {
            c->loop_fade += 1.0f / (float)(0.045 * sr);
            if (c->loop_fade > 1.0f) {
                c->loop_fade = 1.0f;
            }
        }
        sig_l = l_s * c->loop_fade;
        sig_r = r_s * c->loop_fade;
    } else {
        double dt = 1.0 / sr;
        float base_wait_f = accent_sync_spacing(spacing_sec, randomize, &c->last_spacing, &c->last_rand, &c->next_trig_sec);

        int busy = (c->rep_left > 0);
        for (int v = 0; v < PS_CUSTOM_VOICES && !busy; v++) {
            if (c->voices[v].active) {
                busy = 1;
            }
        }
        if (!busy) {
            c->trig_timer += dt;
        }

        int drift_armed = (on_drift && any_drift_on) ? 1 : 0;
        if (drift_trig && drift_armed && !busy) {
            c->drift_pending = 1;
        }
        if (!drift_armed) {
            c->drift_pending = 0;
        }
        int cross_blocked = (*last_slot != slot_id && *guard_sec < PS_ACCENT_GUARD_SEC);
        int timer_fire = (!busy && !on_drift && !cross_blocked && c->trig_timer >= c->next_trig_sec);
        int drift_fire = (!busy && c->drift_pending && !cross_blocked && c->trig_timer >= 2.0);

        if (manual_trig || drift_fire || timer_fire) {
            c->drift_pending = 0;
            c->trig_timer = 0.0;
            c->next_trig_sec = accent_next_wait((double)base_wait_f, randomize, rng);
            int reps = (repeats < 1) ? 1 : ((repeats > 3) ? 3 : repeats);
            c->rep_left = reps - 1;
            c->rep_timer = 0.0;
            c->rep_vel = 0.68f;
            c->rep_next_sec = accent_next_rep(randomize, rng);

            int v = c->next_voice;
            c->next_voice = (c->next_voice + 1) % PS_CUSTOM_VOICES;
            c->voices[v].active = 1;
            c->voices[v].pos = 0.0;
            c->voices[v].vel = 1.0f;
            c->was_playing = 1;
            *guard_sec = 0.0;
            *last_slot = slot_id;
        } else if (c->rep_left > 0) {
            c->rep_timer += dt;
            if (c->rep_timer >= c->rep_next_sec) {
                c->rep_timer = 0.0;
                c->rep_left--;
                int v = c->next_voice;
                c->next_voice = (c->next_voice + 1) % PS_CUSTOM_VOICES;
                c->voices[v].active = 1;
                c->voices[v].pos = 0.0;
                c->voices[v].vel = c->rep_vel;
                c->rep_vel *= 0.68f;
                c->rep_next_sec = accent_next_rep(randomize, rng);
                c->was_playing = 1;
                *guard_sec = 0.0;
                *last_slot = slot_id;
            }
        }

        double cap;
        double fade_len = 0.150 * src_sr;
        if (on_drift) {
            if (drift_len_sec > 60.0f) {
                cap = (double)frames;
            } else {
                double len_f = (double)ps_clampf(drift_len_sec, 4.0f, 60.0f) * src_sr;
                cap = (len_f < (double)frames) ? len_f : (double)frames;
                if (cap < (double)frames) {
                    fade_len = 0.600 * src_sr;
                    if (fade_len > cap * 0.25) {
                        fade_len = cap * 0.25;
                    }
                }
            }
        } else {
            cap = (double)((accent_frames > 0 && accent_frames <= frames) ? accent_frames : frames);
        }
        int any_active = 0;

        for (int v = 0; v < PS_CUSTOM_VOICES; v++) {
            if (!c->voices[v].active) {
                continue;
            }
            if (c->voices[v].pos >= cap) {
                c->voices[v].active = 0;
                continue;
            }
            any_active = 1;
            float vl = 0.0f, vr = 0.0f;
            ps_read_src_interp(sl, sr_buf, frames, c->voices[v].pos, &vl, &vr);
            float env = c->voices[v].vel;
            double rem = cap - c->voices[v].pos;
            if (fade_len > 1.0 && rem < fade_len) {
                env *= (float)(rem / fade_len);
            }
            sig_l += vl * env;
            sig_r += vr * env;
            c->voices[v].pos += inc;
        }

        if (c->was_playing && !any_active && c->rep_left == 0) {
            c->was_playing = 0;
            c->trig_timer = 0.0;
            c->next_trig_sec = accent_next_wait((double)base_wait_f, randomize, rng);
            c->accent_done++;
        }
    }

    if (wide) {
        float lp_c = (float)(PS_TWO_PI * 130.0 / sr);
        if (lp_c > 0.25f) {
            lp_c = 0.25f;
        }
        c->wide_lp_l = ps_flush_denormal(c->wide_lp_l + lp_c * (sig_l - c->wide_lp_l));
        c->wide_lp2_l = ps_flush_denormal(c->wide_lp2_l + lp_c * (c->wide_lp_l - c->wide_lp2_l));
        c->wide_lp_r = ps_flush_denormal(c->wide_lp_r + lp_c * (sig_r - c->wide_lp_r));
        c->wide_lp2_r = ps_flush_denormal(c->wide_lp2_r + lp_c * (c->wide_lp_r - c->wide_lp2_r));
        float lo_m = 0.5f * (c->wide_lp2_l + c->wide_lp2_r);
        float hi_l = sig_l - c->wide_lp2_l;
        float hi_r = sig_r - c->wide_lp2_r;
        float mid = 0.5f * (hi_l + hi_r) * 0.85f;
        float side = 0.5f * (hi_l - hi_r) * 1.85f;
        *out_l = lo_m + mid + side;
        *out_r = lo_m + mid - side;
    } else {
        c->wide_lp_l = 0.0f;
        c->wide_lp_r = 0.0f;
        c->wide_lp2_l = 0.0f;
        c->wide_lp2_r = 0.0f;
        *out_l = sig_l;
        *out_r = sig_r;
    }
}
