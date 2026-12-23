#include "amdgpu_dce.h"

/*
 * Этап 1a — строго READ-ONLY диагностика Polaris 10 (GMC 8.1 / DCE 11.2).
 * Никаких записей в регистры дисплея, PLL, I2C, курсора или контроллера памяти.
 */
int amdgpu_dce_probe_readonly(amdgpu_device_t *adev) {
    if (!adev || !adev->present || !adev->mmio) {
        amdgpu_log_str("[AMDGPU-DCE] Probe skipped: device not ready.\r\n");
        return -1;
    }

    if (adev->family != AMDGPU_FAMILY_VI) {
        amdgpu_log_str("[AMDGPU-DCE] Probe skipped: DCE 11.2 probe targets VI/Polaris only.\r\n");
        return -1;
    }

    amdgpu_log_str("[AMDGPU-DCE] === Stage 1a: Read-Only DCE 11.2 / GMC 8.1 Probe ===\r\n");

    /* 1. GMC 8.1: реальное окно VRAM в GPU MC */
    uint32_t fb_loc = amdgpu_rreg32(adev, mmMC_VM_FB_LOCATION);
    uint32_t fb_base_mb = (fb_loc & MC_VM_FB_LOCATION__FB_BASE_MASK) >> MC_VM_FB_LOCATION__FB_BASE__SHIFT;
    uint32_t fb_top_mb  = (fb_loc & MC_VM_FB_LOCATION__FB_TOP_MASK) >> MC_VM_FB_LOCATION__FB_TOP__SHIFT;

    amdgpu_log_kv_hex("GMC mmMC_VM_FB_LOCATION", fb_loc);
    amdgpu_log_kv_hex("GMC FB_BASE (raw field)", fb_base_mb);
    amdgpu_log_kv_hex("GMC FB_TOP  (raw field)", fb_top_mb);
    if (fb_loc != 0 && fb_loc != 0xFFFFFFFFU && fb_top_mb >= fb_base_mb) {
        uint64_t mc_span_mb = (uint64_t)(fb_top_mb - fb_base_mb) + 1ULL;
        amdgpu_log_str("[AMDGPU-DCE] GMC FB span = ");
        amdgpu_log_dec(mc_span_mb);
        amdgpu_log_str(" MB (expected ~8192 MB on RX 580 8GB)\r\n");
    }

    /* 2. DCE 11.2: CRTC0 (базовый инстанс) */
    amdgpu_dce_crtc_snapshot_t c0;
    c0.crtc_control            = amdgpu_rreg32(adev, mmCRTC_CONTROL);
    c0.crtc_status             = amdgpu_rreg32(adev, mmCRTC_STATUS);
    c0.crtc_status_pos         = amdgpu_rreg32(adev, mmCRTC_STATUS_POSITION);
    c0.crtc_h_total            = amdgpu_rreg32(adev, mmCRTC_H_TOTAL);
    c0.crtc_v_total            = amdgpu_rreg32(adev, mmCRTC_V_TOTAL);
    c0.crtc_update_lock        = amdgpu_rreg32(adev, mmCRTC_UPDATE_LOCK);
    c0.crtc_double_buffer_ctrl = amdgpu_rreg32(adev, mmCRTC_DOUBLE_BUFFER_CONTROL);

    uint32_t crtc_en = (c0.crtc_control & CRTC_CONTROL__CRTC_MASTER_EN_MASK) >> CRTC_CONTROL__CRTC_MASTER_EN__SHIFT;
    amdgpu_log_str("[AMDGPU-DCE] -- CRTC0 (read-only) --\r\n");
    amdgpu_log_kv_hex("CRTC0 CONTROL", c0.crtc_control);
    amdgpu_log_kv_hex("CRTC0 MASTER_EN", crtc_en);
    amdgpu_log_kv_hex("CRTC0 STATUS", c0.crtc_status);
    amdgpu_log_kv_hex("CRTC0 STATUS_POSITION", c0.crtc_status_pos);
    amdgpu_log_kv_hex("CRTC0 H_TOTAL", c0.crtc_h_total);
    amdgpu_log_kv_hex("CRTC0 V_TOTAL", c0.crtc_v_total);
    amdgpu_log_kv_hex("CRTC0 UPDATE_LOCK", c0.crtc_update_lock);
    amdgpu_log_kv_hex("CRTC0 DOUBLE_BUFFER_CTRL", c0.crtc_double_buffer_ctrl);

    /* 3. DCE 11.2: GRPH0 (primary scanout surface) */
    c0.grph_enable    = amdgpu_rreg32(adev, mmGRPH_ENABLE);
    c0.grph_control   = amdgpu_rreg32(adev, mmGRPH_CONTROL);
    c0.grph_addr_lo   = amdgpu_rreg32(adev, mmGRPH_PRIMARY_SURFACE_ADDRESS);
    c0.grph_addr_hi   = amdgpu_rreg32(adev, mmGRPH_PRIMARY_SURFACE_ADDRESS_HIGH);
    c0.grph_addr_mc   = ((uint64_t)c0.grph_addr_hi << 32) | (uint64_t)c0.grph_addr_lo;
    c0.grph_pitch     = amdgpu_rreg32(adev, mmGRPH_PITCH);
    c0.grph_x_end     = amdgpu_rreg32(adev, mmGRPH_X_END);
    c0.grph_y_end     = amdgpu_rreg32(adev, mmGRPH_Y_END);
    c0.grph_update    = amdgpu_rreg32(adev, mmGRPH_UPDATE);
    c0.grph_flip_ctrl = amdgpu_rreg32(adev, mmGRPH_FLIP_CONTROL);

    uint32_t grph_en      = (c0.grph_enable & GRPH_ENABLE__GRPH_ENABLE_MASK) >> GRPH_ENABLE__GRPH_ENABLE__SHIFT;
    uint32_t flip_pending = (c0.grph_update & GRPH_UPDATE__GRPH_SURFACE_UPDATE_PENDING_MASK) >> GRPH_UPDATE__GRPH_SURFACE_UPDATE_PENDING__SHIFT;
    uint32_t h_retrace_en = (c0.grph_flip_ctrl & GRPH_FLIP_CONTROL__GRPH_SURFACE_UPDATE_H_RETRACE_EN_MASK) >> GRPH_FLIP_CONTROL__GRPH_SURFACE_UPDATE_H_RETRACE_EN__SHIFT;

    amdgpu_log_str("[AMDGPU-DCE] -- GRPH0 Scanout (read-only) --\r\n");
    amdgpu_log_kv_hex("GRPH0 ENABLE", grph_en);
    amdgpu_log_kv_hex("GRPH0 CONTROL", c0.grph_control);
    amdgpu_log_kv_hex("GRPH0 PRIMARY_ADDR_MC", c0.grph_addr_mc);
    amdgpu_log_kv_hex("GRPH0 PITCH", c0.grph_pitch);
    amdgpu_log_kv_hex("GRPH0 X_END", c0.grph_x_end);
    amdgpu_log_kv_hex("GRPH0 Y_END", c0.grph_y_end);
    amdgpu_log_kv_hex("GRPH0 UPDATE", c0.grph_update);
    amdgpu_log_kv_hex("GRPH0 UPDATE_PENDING", flip_pending);
    amdgpu_log_kv_hex("GRPH0 FLIP_CONTROL", c0.grph_flip_ctrl);
    amdgpu_log_kv_hex("GRPH0 H_RETRACE_EN", h_retrace_en);

    /* 4. DCE 11.2: CUR0 (аппаратный курсор) */
    c0.cur_control  = amdgpu_rreg32(adev, mmCUR_CONTROL);
    c0.cur_addr_lo  = amdgpu_rreg32(adev, mmCUR_SURFACE_ADDRESS);
    c0.cur_addr_hi  = amdgpu_rreg32(adev, mmCUR_SURFACE_ADDRESS_HIGH);
    c0.cur_size     = amdgpu_rreg32(adev, mmCUR_SIZE);
    c0.cur_position = amdgpu_rreg32(adev, mmCUR_POSITION);
    c0.cur_hot_spot = amdgpu_rreg32(adev, mmCUR_HOT_SPOT);
    c0.cur_update   = amdgpu_rreg32(adev, mmCUR_UPDATE);

    uint32_t cur_en = (c0.cur_control & CUR_CONTROL__CURSOR_EN_MASK) >> CUR_CONTROL__CURSOR_EN__SHIFT;
    amdgpu_log_str("[AMDGPU-DCE] -- CUR0 Hardware Cursor (read-only) --\r\n");
    amdgpu_log_kv_hex("CUR0 CONTROL", c0.cur_control);
    amdgpu_log_kv_hex("CUR0 CURSOR_EN", cur_en);
    amdgpu_log_kv_hex("CUR0 ADDR_LO", c0.cur_addr_lo);
    amdgpu_log_kv_hex("CUR0 ADDR_HI", c0.cur_addr_hi);
    amdgpu_log_kv_hex("CUR0 SIZE", c0.cur_size);
    amdgpu_log_kv_hex("CUR0 POSITION", c0.cur_position);
    amdgpu_log_kv_hex("CUR0 HOT_SPOT", c0.cur_hot_spot);
    amdgpu_log_kv_hex("CUR0 UPDATE", c0.cur_update);

    /* 5. DCE 11.2: DC I2C / DDC (состояние линий перед будущим чтением EDID по HDMI) */
    amdgpu_dce_i2c_snapshot_t i2c;
    i2c.control     = amdgpu_rreg32(adev, mmDC_I2C_CONTROL);
    i2c.arbitration = amdgpu_rreg32(adev, mmDC_I2C_ARBITRATION);
    i2c.sw_status   = amdgpu_rreg32(adev, mmDC_I2C_SW_STATUS);
    i2c.ddc_speed[0] = amdgpu_rreg32(adev, mmDC_I2C_DDC1_SPEED);
    i2c.ddc_setup[0] = amdgpu_rreg32(adev, mmDC_I2C_DDC1_SETUP);
    i2c.ddc_speed[1] = amdgpu_rreg32(adev, mmDC_I2C_DDC2_SPEED);
    i2c.ddc_setup[1] = amdgpu_rreg32(adev, mmDC_I2C_DDC2_SETUP);
    i2c.ddc_speed[2] = amdgpu_rreg32(adev, mmDC_I2C_DDC3_SPEED);
    i2c.ddc_setup[2] = amdgpu_rreg32(adev, mmDC_I2C_DDC3_SETUP);
    i2c.ddc_speed[3] = amdgpu_rreg32(adev, mmDC_I2C_DDC4_SPEED);
    i2c.ddc_setup[3] = amdgpu_rreg32(adev, mmDC_I2C_DDC4_SETUP);
    i2c.ddc_speed[4] = amdgpu_rreg32(adev, mmDC_I2C_DDC5_SPEED);
    i2c.ddc_setup[4] = amdgpu_rreg32(adev, mmDC_I2C_DDC5_SETUP);
    i2c.ddc_speed[5] = amdgpu_rreg32(adev, mmDC_I2C_DDC6_SPEED);
    i2c.ddc_setup[5] = amdgpu_rreg32(adev, mmDC_I2C_DDC6_SETUP);
    i2c.ddcvga_speed = amdgpu_rreg32(adev, mmDC_I2C_DDCVGA_SPEED);
    i2c.ddcvga_setup = amdgpu_rreg32(adev, mmDC_I2C_DDCVGA_SETUP);

    uint32_t ddc_sel = (i2c.control & DC_I2C_CONTROL__DC_I2C_DDC_SELECT_MASK) >> DC_I2C_CONTROL__DC_I2C_DDC_SELECT__SHIFT;
    amdgpu_log_str("[AMDGPU-DCE] -- DC I2C / DDC (read-only) --\r\n");
    amdgpu_log_kv_hex("DC_I2C CONTROL", i2c.control);
    amdgpu_log_kv_hex("DC_I2C DDC_SELECT", ddc_sel);
    amdgpu_log_kv_hex("DC_I2C ARBITRATION", i2c.arbitration);
    amdgpu_log_kv_hex("DC_I2C SW_STATUS", i2c.sw_status);
    for (int i = 0; i < 6; i++) {
        amdgpu_log_str("[AMDGPU-DCE] DDC");
        amdgpu_log_dec((uint64_t)(i + 1));
        amdgpu_log_str(" SPEED=");
        amdgpu_log_hex(i2c.ddc_speed[i]);
        amdgpu_log_str(" SETUP=");
        amdgpu_log_hex(i2c.ddc_setup[i]);
        amdgpu_log_str("\r\n");
    }
    amdgpu_log_kv_hex("DDCVGA SPEED", i2c.ddcvga_speed);
    amdgpu_log_kv_hex("DDCVGA SETUP", i2c.ddcvga_setup);

    amdgpu_log_str("[AMDGPU-DCE] === Stage 1a Read-Only Probe Complete ===\r\n");
    return 0;
}
