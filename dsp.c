/**
 * @file dsp.c
 * @brief RT-safe Post-Cloud Space (Modulated Ping-Pong Delay + FDN Hall Reverb)
 *        and Layer C/D Overlay DSP (Soft Rain, Ocean Waves, Bell/Bowl, Custom Sample).
 */

#include "internal.h"
#include <math.h>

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

    float rh_l = rin_l - fx->rev_hpf_xl + cfg->rev_hpf_r * fx->rev_hpf_yl;
    fx->rev_hpf_xl = rin_l;
    fx->rev_hpf_yl = ps_flush_denormal(rh_l);

    float rh_r = rin_r - fx->rev_hpf_xr + cfg->rev_hpf_r * fx->rev_hpf_yr;
    fx->rev_hpf_xr = rin_r;
    fx->rev_hpf_yr = ps_flush_denormal(rh_r);

    float dif_l = fx_allpass_tick(&fx->ap_l[0], fx->rev_hpf_yl, 0.55f);
    dif_l = fx_allpass_tick(&fx->ap_l[1], dif_l, 0.52f);
    float dif_r = fx_allpass_tick(&fx->ap_r[0], fx->rev_hpf_yr, 0.55f);
    dif_r = fx_allpass_tick(&fx->ap_r[1], dif_r, 0.52f);

    float d[PS_FX_FDN_CH];
    for (int c = 0; c < PS_FX_FDN_CH; c++) {
        float raw = fx->fdn_buf[c][fx->fdn_idx[c]];
        fx->fdn_damp[c] = ps_flush_denormal(fx->fdn_damp[c] + cfg->fdn_lp_c * (raw - fx->fdn_damp[c]));
        d[c] = fx->fdn_damp[c];
    }

    float h0 = 0.5f * (d[0] + d[1] + d[2] + d[3]);
    float h1 = 0.5f * (d[0] - d[1] + d[2] - d[3]);
    float h2 = 0.5f * (d[0] + d[1] - d[2] - d[3]);
    float h3 = 0.5f * (d[0] - d[1] - d[2] + d[3]);

    float mid = (dif_l + dif_r) * 0.5f;
    fx->fdn_buf[0][fx->fdn_idx[0]] = ps_flush_denormal((h0 * cfg->fdn_fb) + dif_l * 0.65f);
    fx->fdn_buf[1][fx->fdn_idx[1]] = ps_flush_denormal((h1 * cfg->fdn_fb) + dif_r * 0.65f);
    fx->fdn_buf[2][fx->fdn_idx[2]] = ps_flush_denormal((h2 * cfg->fdn_fb) + mid * 0.60f);
    fx->fdn_buf[3][fx->fdn_idx[3]] = ps_flush_denormal((h3 * cfg->fdn_fb) - mid * 0.55f);

    for (int c = 0; c < PS_FX_FDN_CH; c++) {
        if (++fx->fdn_idx[c] >= fx->fdn_len[c]) {
            fx->fdn_idx[c] = 0;
        }
    }

    *out_wet_l = dly_out_l + (d[0] + d[2]) * 0.85f * cfg->rev_mix;
    *out_wet_r = dly_out_r + (d[1] + d[3]) * 0.85f * cfg->rev_mix;
}

/** @brief Processes one stereo sample of Layer D accents through the Dissolve / Smear cloud (RT-safe). */
void ps_dissolve_process_sample(PsFXDSP *fx, float in_l, float in_r, float amount, float hpf_r, float *out_l, float *out_r) {
    float send = ps_clampf(amount, 0.0f, 1.0f);
    float sl = in_l * send;
    float sr_v = in_r * send;

    float hl = sl - fx->dis_hpf_xl + hpf_r * fx->dis_hpf_yl;
    fx->dis_hpf_xl = sl;
    fx->dis_hpf_yl = ps_flush_denormal(hl);

    float hr = sr_v - fx->dis_hpf_xr + hpf_r * fx->dis_hpf_yr;
    fx->dis_hpf_xr = sr_v;
    fx->dis_hpf_yr = ps_flush_denormal(hr);

    float dif_l = fx_allpass_tick(&fx->dis_ap_l[0], fx->dis_hpf_yl, 0.68f);
    dif_l = fx_allpass_tick(&fx->dis_ap_l[1], dif_l, 0.65f);
    float dif_r = fx_allpass_tick(&fx->dis_ap_r[0], fx->dis_hpf_yr, 0.68f);
    dif_r = fx_allpass_tick(&fx->dis_ap_r[1], dif_r, 0.65f);

    float d[PS_FX_FDN_CH];
    for (int c = 0; c < PS_FX_FDN_CH; c++) {
        float raw = fx->dis_buf[c][fx->dis_idx[c]];
        fx->dis_damp[c] = ps_flush_denormal(fx->dis_damp[c] + 0.36f * (raw - fx->dis_damp[c]));
        d[c] = fx->dis_damp[c];
    }

    float h0 = 0.5f * (d[0] + d[1] + d[2] + d[3]);
    float h1 = 0.5f * (d[0] - d[1] + d[2] - d[3]);
    float h2 = 0.5f * (d[0] + d[1] - d[2] - d[3]);
    float h3 = 0.5f * (d[0] - d[1] - d[2] + d[3]);

    float mid = (dif_l + dif_r) * 0.5f;
    float fb = 0.935f;
    fx->dis_buf[0][fx->dis_idx[0]] = ps_flush_denormal(h0 * fb + dif_l * 0.55f);
    fx->dis_buf[1][fx->dis_idx[1]] = ps_flush_denormal(h1 * fb + dif_r * 0.55f);
    fx->dis_buf[2][fx->dis_idx[2]] = ps_flush_denormal(h2 * fb + mid * 0.50f);
    fx->dis_buf[3][fx->dis_idx[3]] = ps_flush_denormal(h3 * fb - mid * 0.45f);

    for (int c = 0; c < PS_FX_FDN_CH; c++) {
        if (++fx->dis_idx[c] >= fx->dis_len[c]) {
            fx->dis_idx[c] = 0;
        }
    }

    *out_l = (d[0] + d[2]) * 0.72f;
    *out_r = (d[1] + d[3]) * 0.72f;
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

/** @brief Renders one stereo sample of Soft Rain (1 = Drizzle, 2 = Warm Roof Patter, RT-safe). */
void ps_rain_process_sample(PsRainDSP *r, int variant, uint32_t *rng, double sr, float *out_l, float *out_r) {
    int roof = (variant == 2);
    float pl = 0.0f, pr = 0.0f;
    fx_pink_noise_stereo(r->pink_l, r->pink_r, rng, &pl, &pr);

    float lp_c = roof ? 0.11f : 0.24f;
    float hp_c = roof ? 0.975f : 0.91f;
    r->lp_l = ps_flush_denormal(r->lp_l + lp_c * (pl - r->lp_l));
    r->lp_r = ps_flush_denormal(r->lp_r + lp_c * (pr - r->lp_r));
    float bed_l = r->lp_l - r->hp_xl + hp_c * r->hp_yl;
    r->hp_xl = r->lp_l;
    r->hp_yl = ps_flush_denormal(bed_l);
    float bed_r = r->lp_r - r->hp_xr + hp_c * r->hp_yr;
    r->hp_xr = r->lp_r;
    r->hp_yr = ps_flush_denormal(bed_r);

    uint32_t dr = ps_xorshift32(rng);
    uint32_t rate = roof ? 55u : 42u;
    if ((dr & 0xFFFFu) < rate) {
        float u_hz = (float)((dr >> 16) & 0xFFu) / 255.0f;
        float u_amp = (float)((dr >> 24) & 0x7Fu) / 127.0f;
        float hz = roof ? (320.0f + 460.0f * u_hz) : (1800.0f + 3200.0f * u_hz);
        float w = (float)(PS_TWO_PI * (double)hz / sr);
        if (w > 0.72f) {
            w = 0.72f;
        }
        float amp = roof ? (0.12f + 0.16f * u_amp) : (0.16f + 0.24f * u_amp);
        if ((dr >> 31) & 1u) {
            r->drop_w_l = w;
            r->drop_s1_l += amp;
        } else {
            r->drop_w_r = w;
            r->drop_s1_r += amp;
        }
    }

    float damp = roof ? 0.972f : 0.982f;
    r->drop_s1_l = ps_flush_denormal((r->drop_s1_l - r->drop_w_l * r->drop_s2_l) * damp);
    r->drop_s2_l = ps_flush_denormal((r->drop_s2_l + r->drop_w_l * r->drop_s1_l) * damp);
    r->drop_s1_r = ps_flush_denormal((r->drop_s1_r - r->drop_w_r * r->drop_s2_r) * damp);
    r->drop_s2_r = ps_flush_denormal((r->drop_s2_r + r->drop_w_r * r->drop_s1_r) * damp);

    float bed_g = roof ? 0.34f : 0.20f;
    *out_l = r->hp_yl * bed_g + r->drop_s2_l + r->drop_s2_r * 0.20f;
    *out_r = r->hp_yr * bed_g + r->drop_s2_r + r->drop_s2_l * 0.20f;
}

/** @brief Renders one stereo sample of Ocean Waves (1 = Surf, 2 = Deep Swell, RT-safe). */
void ps_waves_process_sample(PsWavesDSP *w, int variant, uint32_t *rng, double sr, float *out_l, float *out_r) {
    int deep = (variant == 2);
    float pl = 0.0f, pr = 0.0f;
    fx_pink_noise_stereo(w->pink_l, w->pink_r, rng, &pl, &pr);

    w->wave_ph_l += (1.0 / (deep ? 18.5 : 11.5)) / sr;
    if (w->wave_ph_l >= 1.0) {
        w->wave_ph_l -= 1.0;
    }
    w->wave_ph_r += (1.0 / (deep ? 22.8 : 14.2)) / sr;
    if (w->wave_ph_r >= 1.0) {
        w->wave_ph_r -= 1.0;
    }

    double phl = w->wave_ph_l;
    double phr = w->wave_ph_r;
    float env_l = (phl < 0.35) ? (0.5f * (1.0f - cosf((float)(M_PI * phl / 0.35)))) : (0.5f * (1.0f + cosf((float)(M_PI * (phl - 0.35) / 0.65))));
    float env_r = (phr < 0.35) ? (0.5f * (1.0f - cosf((float)(M_PI * phr / 0.35)))) : (0.5f * (1.0f + cosf((float)(M_PI * (phr - 0.35) / 0.65))));

    float sub_c = deep ? 0.018f : 0.035f;
    w->wave_lp_l = ps_flush_denormal(w->wave_lp_l + sub_c * (pl - w->wave_lp_l));
    w->wave_lp_r = ps_flush_denormal(w->wave_lp_r + sub_c * (pr - w->wave_lp_r));

    float c_l = deep ? (0.025f + 0.11f * env_l * env_l) : (0.04f + 0.24f * env_l * env_l);
    float c_r = deep ? (0.025f + 0.11f * env_r * env_r) : (0.04f + 0.24f * env_r * env_r);
    w->lp_l = ps_flush_denormal(w->lp_l + c_l * (pl - w->lp_l));
    w->lp_r = ps_flush_denormal(w->lp_r + c_r * (pr - w->lp_r));

    float surf_l = w->lp_l - w->hp_xl + 0.985f * w->hp_yl;
    w->hp_xl = w->lp_l;
    w->hp_yl = ps_flush_denormal(surf_l);
    float surf_r = w->lp_r - w->hp_xr + 0.985f * w->hp_yr;
    w->hp_xr = w->lp_r;
    w->hp_yr = ps_flush_denormal(surf_r);

    float gl = 0.22f + 0.78f * env_l;
    float gr = 0.22f + 0.78f * env_r;
    float sub_g = deep ? 0.44f : 0.34f;
    float foam_g = deep ? 0.12f : 0.27f;
    *out_l = w->wave_lp_l * sub_g * gl + w->hp_yl * foam_g * env_l;
    *out_r = w->wave_lp_r * sub_g * gr + w->hp_yr * foam_g * env_r;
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
    *out_l = c->hp_yl * (bg_lo + bg_mod * mod_l) + bub_l;
    *out_r = c->hp_yr * (bg_lo + bg_mod * mod_r) + bub_r;
}

/** @brief Triggers a single independent Layer E voice (variants 1..3) with drift-locked consonance and calibrated trims (RT-safe). */
static void melodic_voice_trigger(PsMelVoiceDSP *vd, int voice_idx, int variant, int target_key, int scale_mode, int randomize, int drift_locked,
                                  int active_drift_semi, float vel, uint32_t *rng, double sr) {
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

    int semi = 0;
    if (drift_locked) {
        static const int CONS_STEPS[3] = {0, 7, 12};
        int cidx;
        if (randomize || voice_idx == PS_MEL_VOICE_SPARKLE) {
            cidx = (int)(ps_xorshift32(rng) % 3u);
        } else {
            cidx = vd->note_step % 3;
            vd->note_step = (vd->note_step + 1) % 3;
        }
        int cand = active_drift_semi + CONS_STEPS[cidx];
        int rel_pc = ((cand % 12) + 12) % 12;
        if ((PS_SCALE_MASKS[scale_mode] & (1u << rel_pc)) == 0u) {
            cand = active_drift_semi + ((cidx == 1) ? 12 : 0);
        }
        semi = cand;
    } else {
        int step = vd->note_step;
        if (randomize || voice_idx == PS_MEL_VOICE_SPARKLE) {
            step = (int)(ps_xorshift32(rng) % (uint32_t)PS_DRIFT_STEPS);
        } else {
            vd->note_step = (vd->note_step + 1) % PS_DRIFT_STEPS;
        }
        semi = (int)PS_MODE_DRIFT_STEPS[scale_mode][step];
    }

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
        voice_trim = 0.78f;
        if (var == 2) {
            midi = 67 + target_key + semi;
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
            voice_trim = 0.85f;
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
            voice_trim = 0.78f;
        } else {
            midi = 64 + target_key + semi;
            while (midi > 81) {
                midi -= 12;
            }
            while (midi < 64) {
                midi += 12;
            }
        }
    }

    double f0 = 440.0 * pow(2.0, ((double)midi - 69.0) / 12.0);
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
                               int active_drift_semi, int allow_auto, double *guard_sec, int *last_slot, uint32_t *rng, double sr, float *out_dry_l,
                               float *out_dry_r, float *out_rev_l, float *out_rev_r, float *out_fx_l, float *out_fx_r) {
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

            melodic_voice_trigger(vd, v, trig_var, target_key, scale_mode, randomize, any_drift_on, active_drift_semi, 1.0f, rng, sr);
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
                melodic_voice_trigger(vd, PS_MEL_VOICE_SPARKLE, trig_var, target_key, scale_mode, randomize, any_drift_on, active_drift_semi, sv, rng, sr);
                *guard_sec = 0.0;
                *last_slot = slot_id;
            }
        } else if (vd->rep_left > 0) {
            vd->rep_timer += dt;
            if (vd->rep_timer >= vd->rep_next_sec) {
                vd->rep_timer = 0.0;
                vd->rep_left--;
                melodic_voice_trigger(vd, v, trig_var, target_key, scale_mode, randomize, any_drift_on, active_drift_semi, vd->rep_vel, rng, sr);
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

/** @brief Renders one stereo sample of a Layer D custom sample slot with quiet-gap timing, Drift Midpoint trigger, and 2-pole Wide expander (RT-safe). */
void ps_custom_process_sample(PsCustomDSP *c, const float *sl, const float *sr_buf, uint64_t frames, uint64_t accent_frames, double src_sr, uint32_t gen,
                              int loop_mode, int wide, int on_drift, int any_drift_on, int drift_trig, double pitch_ratio, int randomize, float spacing_sec,
                              int repeats, int manual_trig, int slot_id, double *guard_sec, int *last_slot, uint32_t *rng, double sr, float *out_l,
                              float *out_r) {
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

        int drift_only = (on_drift && any_drift_on) ? 1 : 0;
        if (drift_trig && drift_only) {
            c->drift_pending = 1;
        }
        if (!drift_only) {
            c->drift_pending = 0;
        }
        int cross_blocked = (*last_slot != slot_id && *guard_sec < PS_ACCENT_GUARD_SEC);
        int timer_fire = (!busy && !drift_only && !cross_blocked && c->trig_timer >= c->next_trig_sec);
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

        double cap = (double)((accent_frames > 0 && accent_frames <= frames) ? accent_frames : frames);
        double fade_len = 0.150 * src_sr;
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
