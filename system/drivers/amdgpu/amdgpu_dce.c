#include "amdgpu_dce.h"

#define AMDGPU_DCE_I2C_TIMEOUT_ITERS    2000000U
#define AMDGPU_DCE_EDID_ADDR_7BIT       0x50U
#define AMDGPU_DCE_EDID_SIZE            128U

static inline void dce_cpu_pause(void) {
    __asm__ volatile("pause" ::: "memory");
}

static void dce_log_byte_hex(uint8_t b) {
    static const char hex[] = "0123456789ABCDEF";
    char s[3];
    s[0] = hex[(b >> 4) & 0xFU];
    s[1] = hex[b & 0xFU];
    s[2] = '\0';
    amdgpu_log_str(s);
}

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
    amdgpu_log_kv_hex("CRTC0 H_BLANK_START_END", amdgpu_rreg32(adev, mmCRTC_H_BLANK_START_END));
    amdgpu_log_kv_hex("CRTC0 V_BLANK_START_END", amdgpu_rreg32(adev, mmCRTC_V_BLANK_START_END));
    amdgpu_log_kv_hex("CRTC0 H_SYNC_A", amdgpu_rreg32(adev, mmCRTC_H_SYNC_A));
    amdgpu_log_kv_hex("CRTC0 H_SYNC_A_CNTL", amdgpu_rreg32(adev, mmCRTC_H_SYNC_A_CNTL));
    amdgpu_log_kv_hex("CRTC0 V_SYNC_A", amdgpu_rreg32(adev, mmCRTC_V_SYNC_A));
    amdgpu_log_kv_hex("CRTC0 V_SYNC_A_CNTL", amdgpu_rreg32(adev, mmCRTC_V_SYNC_A_CNTL));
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
    amdgpu_log_kv_hex("GRPH0 X_START", amdgpu_rreg32(adev, mmGRPH_X_START));
    amdgpu_log_kv_hex("GRPH0 Y_START", amdgpu_rreg32(adev, mmGRPH_Y_START));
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

    /* 5. DCE 11.2: DC I2C / DDC */
    amdgpu_dce_i2c_snapshot_t i2c;
    i2c.control      = amdgpu_rreg32(adev, mmDC_I2C_CONTROL);
    i2c.arbitration  = amdgpu_rreg32(adev, mmDC_I2C_ARBITRATION);
    i2c.sw_status    = amdgpu_rreg32(adev, mmDC_I2C_SW_STATUS);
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

/* =========================================================================
 * Этап 1b-1: Безопасный опрос DDC1..DDC6 и чтение EDID (I2C адрес 0x50)
 * Не меняет частоты, питание, PLL, CRTC или GMC.
 * ========================================================================= */

static int dce_i2c_acquire(const amdgpu_device_t *adev) {
    uint32_t arb = amdgpu_rreg32(adev, mmDC_I2C_ARBITRATION);
    arb |= DC_I2C_ARBITRATION__DC_I2C_SW_USE_I2C_REG_REQ_MASK;
    amdgpu_wreg32(adev, mmDC_I2C_ARBITRATION, arb);

    for (uint32_t i = 0; i < AMDGPU_DCE_I2C_TIMEOUT_ITERS; i++) {
        uint32_t cur = amdgpu_rreg32(adev, mmDC_I2C_ARBITRATION);
        uint32_t st = (cur & DC_I2C_ARBITRATION__DC_I2C_REG_RW_CNTL_STATUS_MASK) >>
                      DC_I2C_ARBITRATION__DC_I2C_REG_RW_CNTL_STATUS__SHIFT;
        /* На DCE 11.2 / Polaris 10: REG_RW_CNTL_STATUS == 1 означает, что шина отдана SW (подтверждено 0x100005 на RX 580) */
        if (st == 0x1U) {
            amdgpu_log_kv_hex("I2C acquired, ARBITRATION", cur);
            return 0;
        }
        dce_cpu_pause();
    }

    uint32_t last = amdgpu_rreg32(adev, mmDC_I2C_ARBITRATION);
    amdgpu_log_kv_hex("I2C acquire timeout, ARBITRATION", last);
    return -1;
}

static void dce_i2c_release(const amdgpu_device_t *adev) {
    uint32_t arb = amdgpu_rreg32(adev, mmDC_I2C_ARBITRATION);
    arb |= DC_I2C_ARBITRATION__DC_I2C_SW_DONE_USING_I2C_REG_MASK;
    amdgpu_wreg32(adev, mmDC_I2C_ARBITRATION, arb);
}

static const uint32_t g_ddc_speed_regs[6] = {
    mmDC_I2C_DDC1_SPEED, mmDC_I2C_DDC2_SPEED, mmDC_I2C_DDC3_SPEED,
    mmDC_I2C_DDC4_SPEED, mmDC_I2C_DDC5_SPEED, mmDC_I2C_DDC6_SPEED
};

static const uint32_t g_ddc_setup_regs[6] = {
    mmDC_I2C_DDC1_SETUP, mmDC_I2C_DDC2_SETUP, mmDC_I2C_DDC3_SETUP,
    mmDC_I2C_DDC4_SETUP, mmDC_I2C_DDC5_SETUP, mmDC_I2C_DDC6_SETUP
};

/*
 * Включаем линию DDCn и задаём безопасный делитель (~28-50 кГц Standard Mode I2C):
 * prescale = 240 (0xF0), ENABLE = 1, TIME_LIMIT = 0xFF, open-drain (DRIVE_EN = 0).
 */
static void dce_i2c_enable_ddc(const amdgpu_device_t *adev, uint32_t ddc_idx,
                               uint32_t *saved_speed, uint32_t *saved_setup) {
    if (ddc_idx >= 6U) return;
    if (saved_speed) *saved_speed = amdgpu_rreg32(adev, g_ddc_speed_regs[ddc_idx]);
    if (saved_setup) *saved_setup = amdgpu_rreg32(adev, g_ddc_setup_regs[ddc_idx]);

    uint32_t spd = amdgpu_rreg32(adev, g_ddc_speed_regs[ddc_idx]);
    spd &= ~DC_I2C_DDC1_SPEED__DC_I2C_DDC1_PRESCALE_MASK;
    spd |= (0x78U << DC_I2C_DDC1_SPEED__DC_I2C_DDC1_PRESCALE__SHIFT) &
           DC_I2C_DDC1_SPEED__DC_I2C_DDC1_PRESCALE_MASK;
    amdgpu_wreg32(adev, g_ddc_speed_regs[ddc_idx], spd);

    uint32_t setup = DC_I2C_DDC1_SETUP__DC_I2C_DDC1_ENABLE_MASK |
                     ((0xFFU << DC_I2C_DDC1_SETUP__DC_I2C_DDC1_TIME_LIMIT__SHIFT) &
                      DC_I2C_DDC1_SETUP__DC_I2C_DDC1_TIME_LIMIT_MASK);
    amdgpu_wreg32(adev, g_ddc_setup_regs[ddc_idx], setup);
}

static void dce_i2c_restore_ddc(const amdgpu_device_t *adev, uint32_t ddc_idx,
                                uint32_t saved_speed, uint32_t saved_setup) {
    if (ddc_idx >= 6U) return;
    amdgpu_wreg32(adev, g_ddc_speed_regs[ddc_idx], saved_speed);
    amdgpu_wreg32(adev, g_ddc_setup_regs[ddc_idx], saved_setup);
}

static void dce_i2c_reset_engine(const amdgpu_device_t *adev, uint32_t ddc_idx) {
    uint32_t arb = amdgpu_rreg32(adev, mmDC_I2C_ARBITRATION);
    amdgpu_wreg32(adev, mmDC_I2C_ARBITRATION, arb | DC_I2C_ARBITRATION__DC_I2C_ABORT_SW_XFER_MASK);
    for (int i = 0; i < 64; i++) dce_cpu_pause();

    uint32_t base_ctrl = (ddc_idx << DC_I2C_CONTROL__DC_I2C_DDC_SELECT__SHIFT) &
                         DC_I2C_CONTROL__DC_I2C_DDC_SELECT_MASK;
    amdgpu_wreg32(adev, mmDC_I2C_CONTROL,
                  base_ctrl | DC_I2C_CONTROL__DC_I2C_SOFT_RESET_MASK |
                  DC_I2C_CONTROL__DC_I2C_SW_STATUS_RESET_MASK);
    for (int i = 0; i < 128; i++) dce_cpu_pause();
    amdgpu_wreg32(adev, mmDC_I2C_CONTROL,
                  base_ctrl | DC_I2C_CONTROL__DC_I2C_SW_STATUS_RESET_MASK);
}

static int dce_i2c_read_chunk(const amdgpu_device_t *adev, uint32_t ddc_idx,
                              uint8_t offset, uint8_t *out, uint32_t len,
                              uint32_t *out_status) {
    if (!out || len == 0 || len > 16U) return -1;

    /* 1. Сброс предыдущего состояния движка + выбор линии DDC */
    dce_i2c_reset_engine(adev, ddc_idx);
    uint32_t ctrl = ((ddc_idx << DC_I2C_CONTROL__DC_I2C_DDC_SELECT__SHIFT) &
                     DC_I2C_CONTROL__DC_I2C_DDC_SELECT_MASK) |
                    DC_I2C_CONTROL__DC_I2C_SW_STATUS_RESET_MASK;
    amdgpu_wreg32(adev, mmDC_I2C_CONTROL, ctrl);

    /* 2. Транзакция 0: запись 1 байта смещения (START, без STOP -> repeated START) */
    uint32_t t0 = DC_I2C_TRANSACTION0__DC_I2C_STOP_ON_NACK0_MASK |
                  DC_I2C_TRANSACTION0__DC_I2C_START0_MASK |
                  ((1U << DC_I2C_TRANSACTION0__DC_I2C_COUNT0__SHIFT) &
                   DC_I2C_TRANSACTION0__DC_I2C_COUNT0_MASK);
    amdgpu_wreg32(adev, mmDC_I2C_TRANSACTION0, t0);

    /* 3. Транзакция 1: чтение len байт (RW=1, START, STOP) */
    uint32_t t1 = DC_I2C_TRANSACTION1__DC_I2C_RW1_MASK |
                  DC_I2C_TRANSACTION1__DC_I2C_STOP_ON_NACK1_MASK |
                  DC_I2C_TRANSACTION1__DC_I2C_START1_MASK |
                  DC_I2C_TRANSACTION1__DC_I2C_STOP1_MASK |
                  ((len << DC_I2C_TRANSACTION1__DC_I2C_COUNT1__SHIFT) &
                   DC_I2C_TRANSACTION1__DC_I2C_COUNT1_MASK);
    amdgpu_wreg32(adev, mmDC_I2C_TRANSACTION1, t1);

    /* 4. Запись TX-буфера в DC_I2C_DATA: [0xA0, offset, 0xA1] */
    uint32_t addr_wr = (uint32_t)(AMDGPU_DCE_EDID_ADDR_7BIT << 1);
    uint32_t addr_rd = addr_wr | 1U;

    amdgpu_wreg32(adev, mmDC_I2C_DATA,
                  DC_I2C_DATA__DC_I2C_INDEX_WRITE_MASK |
                  ((0U << DC_I2C_DATA__DC_I2C_INDEX__SHIFT) & DC_I2C_DATA__DC_I2C_INDEX_MASK) |
                  ((addr_wr << DC_I2C_DATA__DC_I2C_DATA__SHIFT) & DC_I2C_DATA__DC_I2C_DATA_MASK));
    amdgpu_wreg32(adev, mmDC_I2C_DATA,
                  (((uint32_t)offset) << DC_I2C_DATA__DC_I2C_DATA__SHIFT) & DC_I2C_DATA__DC_I2C_DATA_MASK);
    amdgpu_wreg32(adev, mmDC_I2C_DATA,
                  (addr_rd << DC_I2C_DATA__DC_I2C_DATA__SHIFT) & DC_I2C_DATA__DC_I2C_DATA_MASK);

    /* 5. Запуск 2 транзакций (TRANSACTION_COUNT = 1 означает 2 транзакции: 0 и 1) */
    ctrl = ((ddc_idx << DC_I2C_CONTROL__DC_I2C_DDC_SELECT__SHIFT) &
            DC_I2C_CONTROL__DC_I2C_DDC_SELECT_MASK) |
           ((1U << DC_I2C_CONTROL__DC_I2C_TRANSACTION_COUNT__SHIFT) &
            DC_I2C_CONTROL__DC_I2C_TRANSACTION_COUNT_MASK) |
           DC_I2C_CONTROL__DC_I2C_GO_MASK;
    amdgpu_wreg32(adev, mmDC_I2C_CONTROL, ctrl);
    uint32_t ctrl_rb = amdgpu_rreg32(adev, mmDC_I2C_CONTROL);
    if (offset == 0x00U) {
        amdgpu_log_str("[AMDGPU-DCE] DDC");
        amdgpu_log_dec(ddc_idx + 1U);
        amdgpu_log_str(" CTRL_AFTER_GO=");
        amdgpu_log_hex(ctrl_rb);
        amdgpu_log_str("\r\n");
    }

    /* 6. Ожидание завершения со строгим таймаутом */
    uint32_t st = 0;
    uint32_t err_mask = DC_I2C_SW_STATUS__DC_I2C_SW_ABORTED_MASK |
                        DC_I2C_SW_STATUS__DC_I2C_SW_TIMEOUT_MASK |
                        DC_I2C_SW_STATUS__DC_I2C_SW_INTERRUPTED_MASK |
                        DC_I2C_SW_STATUS__DC_I2C_SW_BUFFER_OVERFLOW_MASK |
                        DC_I2C_SW_STATUS__DC_I2C_SW_STOPPED_ON_NACK_MASK |
                        DC_I2C_SW_STATUS__DC_I2C_SW_NACK0_MASK |
                        DC_I2C_SW_STATUS__DC_I2C_SW_NACK1_MASK;
    int done = 0;
    for (uint32_t i = 0; i < AMDGPU_DCE_I2C_TIMEOUT_ITERS; i++) {
        st = amdgpu_rreg32(adev, mmDC_I2C_SW_STATUS);
        if (st & (DC_I2C_SW_STATUS__DC_I2C_SW_DONE_MASK | err_mask)) {
            done = 1;
            break;
        }
        dce_cpu_pause();
    }

    if (out_status) *out_status = st;
    if (!done || (st & err_mask) || !(st & DC_I2C_SW_STATUS__DC_I2C_SW_DONE_MASK)) {
        if (!done) {
            dce_i2c_reset_engine(adev, ddc_idx);
        }
        return -2;
    }

    /* 7. Чтение RX-байт из DC_I2C_DATA с индекса 3 (пропуская TX [0xA0, offset, 0xA1]) */
    amdgpu_wreg32(adev, mmDC_I2C_DATA,
                  DC_I2C_DATA__DC_I2C_INDEX_WRITE_MASK |
                  ((3U << DC_I2C_DATA__DC_I2C_INDEX__SHIFT) & DC_I2C_DATA__DC_I2C_INDEX_MASK) |
                  DC_I2C_DATA__DC_I2C_DATA_RW_MASK);

    for (uint32_t i = 0; i < len; i++) {
        uint32_t val = amdgpu_rreg32(adev, mmDC_I2C_DATA);
        out[i] = (uint8_t)((val & DC_I2C_DATA__DC_I2C_DATA_MASK) >> DC_I2C_DATA__DC_I2C_DATA__SHIFT);
    }

    return 0;
}

static void dce_log_edid_dtd(const uint8_t *edid) {
    /* Декодируем 3-буквенный PNP ID производителя (байты 8..9) */
    uint16_t mfg = ((uint16_t)edid[8] << 8) | (uint16_t)edid[9];
    char mfg_str[4];
    mfg_str[0] = (char)('A' + ((mfg >> 10) & 0x1FU) - 1U);
    mfg_str[1] = (char)('A' + ((mfg >> 5) & 0x1FU) - 1U);
    mfg_str[2] = (char)('A' + (mfg & 0x1FU) - 1U);
    mfg_str[3] = '\0';
    amdgpu_log_str("[AMDGPU-DCE] EDID Manufacturer: ");
    amdgpu_log_str(mfg_str);
    amdgpu_log_str(", Product: ");
    amdgpu_log_hex((uint32_t)edid[10] | ((uint32_t)edid[11] << 8));
    amdgpu_log_str("\r\n");

    /* Первый Detailed Timing Descriptor (смещение 54 / 0x36) */
    const uint8_t *d = edid + 54;
    uint32_t pclk_10khz = (uint32_t)d[0] | ((uint32_t)d[1] << 8);
    if (pclk_10khz == 0) {
        amdgpu_log_str("[AMDGPU-DCE] EDID DTD0: empty\r\n");
        return;
    }
    uint32_t h_active = (uint32_t)d[2] | (((uint32_t)(d[4] >> 4) & 0xFU) << 8);
    uint32_t h_blank  = (uint32_t)d[3] | (((uint32_t)d[4] & 0xFU) << 8);
    uint32_t v_active = (uint32_t)d[5] | (((uint32_t)(d[7] >> 4) & 0xFU) << 8);
    uint32_t v_blank  = (uint32_t)d[6] | (((uint32_t)d[7] & 0xFU) << 8);
    uint32_t h_sync_off = (uint32_t)d[8] | (((uint32_t)(d[11] >> 6) & 0x3U) << 8);
    uint32_t h_sync_w   = (uint32_t)d[9] | (((uint32_t)(d[11] >> 4) & 0x3U) << 8);
    uint32_t v_sync_off = ((uint32_t)(d[10] >> 4) & 0xFU) | (((uint32_t)(d[11] >> 2) & 0x3U) << 4);
    uint32_t v_sync_w   = ((uint32_t)d[10] & 0xFU) | (((uint32_t)d[11] & 0x3U) << 4);

    uint64_t h_total = (uint64_t)(h_active + h_blank);
    uint64_t v_total = (uint64_t)(v_active + v_blank);
    uint64_t pclk_hz = (uint64_t)pclk_10khz * 10000ULL;
    uint64_t refresh_hz = (h_total && v_total) ? (pclk_hz / (h_total * v_total)) : 0ULL;

    amdgpu_log_str("[AMDGPU-DCE] EDID preferred mode: ");
    amdgpu_log_dec(h_active);
    amdgpu_log_str("x");
    amdgpu_log_dec(v_active);
    amdgpu_log_str("@");
    amdgpu_log_dec(refresh_hz);
    amdgpu_log_str("Hz (pclk=");
    amdgpu_log_dec((uint64_t)pclk_10khz * 10ULL);
    amdgpu_log_str(" kHz)\r\n");

    amdgpu_log_str("[AMDGPU-DCE] EDID timings: h_total=");
    amdgpu_log_dec(h_total);
    amdgpu_log_str(" h_sync=");
    amdgpu_log_dec(h_sync_off);
    amdgpu_log_str("/");
    amdgpu_log_dec(h_sync_w);
    amdgpu_log_str(" v_total=");
    amdgpu_log_dec(v_total);
    amdgpu_log_str(" v_sync=");
    amdgpu_log_dec(v_sync_off);
    amdgpu_log_str("/");
    amdgpu_log_dec(v_sync_w);
    amdgpu_log_str("\r\n");

    /* Компактный дамп всех 128 байт EDID */
    for (uint32_t row = 0; row < AMDGPU_DCE_EDID_SIZE; row += 16) {
        amdgpu_log_str("[AMDGPU-DCE] EDID+");
        dce_log_byte_hex((uint8_t)row);
        amdgpu_log_str(": ");
        for (uint32_t col = 0; col < 16; col++) {
            dce_log_byte_hex(edid[row + col]);
            amdgpu_log_str(" ");
        }
        amdgpu_log_str("\r\n");
    }
}

int amdgpu_dce_i2c_probe_edid(amdgpu_device_t *adev) {
    if (!adev || !adev->present || !adev->mmio) return -1;
    if (adev->family != AMDGPU_FAMILY_VI) return -1;

    amdgpu_log_str("[AMDGPU-DCE] === Stage 1b-4: Safe DDC1..DDC6 Full EDID Read ===\r\n");

    if (dce_i2c_acquire(adev) != 0) {
        amdgpu_log_str("[AMDGPU-DCE] I2C probe aborted: could not acquire arbitration.\r\n");
        return -1;
    }

    int found = -1;
    uint8_t edid[AMDGPU_DCE_EDID_SIZE];

    for (uint32_t ddc = 0; ddc < 6; ddc++) {
        uint32_t saved_speed = 0, saved_setup = 0;
        dce_i2c_enable_ddc(adev, ddc, &saved_speed, &saved_setup);

        uint8_t hdr[16];
        uint32_t st = 0;
        int rc = dce_i2c_read_chunk(adev, ddc, 0x00, hdr, 16, &st);

        amdgpu_log_str("[AMDGPU-DCE] Probe DDC");
        amdgpu_log_dec(ddc + 1);
        amdgpu_log_str(": rc=");
        amdgpu_log_dec((uint64_t)(rc == 0 ? 0 : 1));
        amdgpu_log_str(" sw_status=");
        amdgpu_log_hex(st);
        if (rc == 0) {
            amdgpu_log_str(" bytes=");
            for (int j = 0; j < 16; j++) {
                dce_log_byte_hex(hdr[j]);
                amdgpu_log_str(" ");
            }
        }
        amdgpu_log_str("\r\n");

        if (rc == 0 && found < 0) {
            /* Проверяем магический заголовок EDID: 00 FF FF FF FF FF FF 00 */
            int is_edid = (hdr[0] == 0x00U && hdr[1] == 0xFFU && hdr[2] == 0xFFU && hdr[3] == 0xFFU &&
                           hdr[4] == 0xFFU && hdr[5] == 0xFFU && hdr[6] == 0xFFU && hdr[7] == 0x00U);
            if (is_edid) {
                found = (int)ddc;
                for (int j = 0; j < 16; j++) edid[j] = hdr[j];
                int ok_full = 1;
                for (uint32_t off = 16; off < AMDGPU_DCE_EDID_SIZE; off += 16) {
                    uint32_t st2 = 0;
                    if (dce_i2c_read_chunk(adev, ddc, (uint8_t)off, &edid[off], 16, &st2) != 0) {
                        amdgpu_log_kv_hex("EDID read failed at offset", off);
                        amdgpu_log_kv_hex("EDID fail sw_status", st2);
                        ok_full = 0;
                        break;
                    }
                }
                if (ok_full) {
                    uint8_t sum = 0;
                    for (uint32_t j = 0; j < AMDGPU_DCE_EDID_SIZE; j++) sum = (uint8_t)(sum + edid[j]);
                    amdgpu_log_str("[AMDGPU-DCE] EDID 128B read OK on DDC");
                    amdgpu_log_dec(ddc + 1);
                    amdgpu_log_str(" checksum=");
                    amdgpu_log_hex(sum);
                    amdgpu_log_str("\r\n");
                    dce_log_edid_dtd(edid);
                }
            }
        }

        dce_i2c_restore_ddc(adev, ddc, saved_speed, saved_setup);
    }

    dce_i2c_release(adev);

    amdgpu_log_str("[AMDGPU-DCE] === Stage 1b-1 Complete (found_ddc=");
    if (found >= 0) {
        amdgpu_log_dec((uint64_t)(found + 1));
    } else {
        amdgpu_log_str("none");
    }
    amdgpu_log_str(") ===\r\n");

    return (found >= 0) ? 0 : -2;
}

/* =========================================================================
 * Этап 1c: Безопасный Scanout, Page Flip (VBlank) и аппаратный курсор
 * Работает ТОЛЬКО поверх уже активного GOP/CRTC0 (если карта холодная — выход без записи).
 * ========================================================================= */

#define AMDGPU_DCE_FLIP_TIMEOUT_ITERS   2000000U

int amdgpu_dce_page_flip(const amdgpu_device_t *adev, uint64_t new_mc_addr) {
    if (!adev || !adev->present || !adev->mmio) return -1;
    if (new_mc_addr == 0 || (new_mc_addr & 0xFFFULL) != 0) {
        amdgpu_log_str("[AMDGPU-DCE] PageFlip aborted: unaligned or zero MC address.\r\n");
        return -1;
    }

    uint32_t addr_lo = (uint32_t)(new_mc_addr & 0xFFFFFFFFULL);
    uint32_t addr_hi = (uint32_t)(new_mc_addr >> 32);

    /* Атомарное обновление адреса под CRTC_UPDATE_LOCK */
    amdgpu_wreg32(adev, mmCRTC_UPDATE_LOCK, 1U);
    amdgpu_wreg32(adev, mmGRPH_PRIMARY_SURFACE_ADDRESS_HIGH, addr_hi);
    amdgpu_wreg32(adev, mmGRPH_PRIMARY_SURFACE_ADDRESS, addr_lo);
    amdgpu_wreg32(adev, mmCRTC_UPDATE_LOCK, 0U);

    /* Ждём сброса бита GRPH_SURFACE_UPDATE_PENDING со строгим таймаутом */
    for (uint32_t i = 0; i < AMDGPU_DCE_FLIP_TIMEOUT_ITERS; i++) {
        uint32_t upd = amdgpu_rreg32(adev, mmGRPH_UPDATE);
        if ((upd & GRPH_UPDATE__GRPH_SURFACE_UPDATE_PENDING_MASK) == 0U) {
            return 0;
        }
        dce_cpu_pause();
    }

    amdgpu_log_kv_hex("PageFlip timeout, GRPH_UPDATE", amdgpu_rreg32(adev, mmGRPH_UPDATE));
    return -2;
}

int amdgpu_dce_wait_vblank(const amdgpu_device_t *adev, uint32_t timeout_iters) {
    if (!adev || !adev->present || !adev->mmio) return -1;
    if (timeout_iters == 0U) timeout_iters = 5000000U;

    /* На DCE 11.2 CRTC_STATUS_POSITION: младшие 16 бит — текущая строка Y (0..V_TOTAL-1).
     * Ждём момента перехода счётчика строк вниз (начало нового кадра / VBlank). */
    uint32_t prev_y = amdgpu_rreg32(adev, mmCRTC_STATUS_POSITION) & 0xFFFFU;
    for (uint32_t i = 0; i < timeout_iters; i++) {
        uint32_t cur_y = amdgpu_rreg32(adev, mmCRTC_STATUS_POSITION) & 0xFFFFU;
        if (cur_y < prev_y) {
            return 0;
        }
        prev_y = cur_y;
        dce_cpu_pause();
    }
    return -2;
}

static const amdgpu_device_t *g_dce_active_dev = 0;
static volatile int g_dce_scanout_active = 0;
static uint32_t g_dce_width = 0;
static uint32_t g_dce_height = 0;

int amdgpu_dce_is_active(void) {
    return (g_dce_scanout_active && g_dce_active_dev &&
            g_dce_active_dev->present && g_dce_active_dev->mmio) ? 1 : 0;
}

int amdgpu_dce_move_cursor(const amdgpu_device_t *adev, uint32_t x, uint32_t y) {
    if (!adev || !adev->present || !adev->mmio) return -1;
    amdgpu_wreg32(adev, mmCUR_POSITION, ((x & 0x3FFFU) << 16) | (y & 0x3FFFU));
    return 0;
}

int amdgpu_dce_move_cursor_active(uint32_t x, uint32_t y) {
    if (!amdgpu_dce_is_active()) return -1;
    if (g_dce_width > 0U && x >= g_dce_width) x = g_dce_width - 1U;
    if (g_dce_height > 0U && y >= g_dce_height) y = g_dce_height - 1U;
    return amdgpu_dce_move_cursor(g_dce_active_dev, x, y);
}

int amdgpu_dce_set_cursor(const amdgpu_device_t *adev, uint64_t cur_mc_addr,
                          uint32_t width, uint32_t height, uint32_t x, uint32_t y) {
    if (!adev || !adev->present || !adev->mmio) return -1;
    if (cur_mc_addr == 0 || (cur_mc_addr & 0xFFFULL) != 0) return -1;
    if (width == 0 || height == 0 || width > 128U || height > 128U) return -1;

    uint32_t addr_lo = (uint32_t)(cur_mc_addr & 0xFFFFFFFFULL);
    uint32_t addr_hi = (uint32_t)(cur_mc_addr >> 32);

    amdgpu_wreg32(adev, mmCUR_SURFACE_ADDRESS_HIGH, addr_hi);
    amdgpu_wreg32(adev, mmCUR_SURFACE_ADDRESS, addr_lo);
    amdgpu_wreg32(adev, mmCUR_SIZE, ((width - 1U) << 16) | (height - 1U));
    amdgpu_wreg32(adev, mmCUR_HOT_SPOT, ((width / 2U) << 16) | (height / 2U));
    amdgpu_dce_move_cursor(adev, x, y);

    uint32_t cur_ctrl = amdgpu_rreg32(adev, mmCUR_CONTROL);
    cur_ctrl &= ~CUR_CONTROL__CURSOR_MODE_MASK;
    cur_ctrl |= (2U << CUR_CONTROL__CURSOR_MODE__SHIFT) & CUR_CONTROL__CURSOR_MODE_MASK;
    cur_ctrl |= CUR_CONTROL__CURSOR_EN_MASK;
    amdgpu_wreg32(adev, mmCUR_CONTROL, cur_ctrl);
    amdgpu_log_kv_hex("CUR0 CONTROL after enable", amdgpu_rreg32(adev, mmCUR_CONTROL));
    return 0;
}

static void dce_flush_vram_range(const void *addr, uint64_t bytes) {
    const uint8_t *p = (const uint8_t *)addr;
    __asm__ volatile("mfence" ::: "memory");
    for (uint64_t off = 0; off < bytes; off += 64ULL) {
        __asm__ volatile("clflush (%0)" :: "r"(p + off) : "memory");
    }
    __asm__ volatile("mfence" ::: "memory");
}

static void dce_fill_test_pattern(volatile uint32_t *fb, uint32_t width, uint32_t height,
                                  uint32_t pitch_px, uint32_t variant) {
    for (uint32_t y = 0; y < height; y++) {
        volatile uint32_t *row = fb + (uint64_t)y * pitch_px;
        for (uint32_t x = 0; x < width; x++) {
            uint32_t color;
            if (variant == 0) {
                /* fb0: чистый тёмно-синий с белой рамкой */
                if (x < 12 || y < 12 || x >= width - 12 || y >= height - 12) {
                    color = 0xFFFFFFFFU;
                } else {
                    color = 0xFF103080U;
                }
            } else {
                /* fb1: 4 чистых вертикальных полосы (Red / Green / Blue / White) */
                uint32_t band = (x * 4U) / width;
                if (band == 0U)      color = 0xFFFF2020U;
                else if (band == 1U) color = 0xFF20FF20U;
                else if (band == 2U) color = 0xFF2060FFU;
                else                 color = 0xFFFFFFFFU;
            }
            row[x] = color;
        }
    }
}

static void dce_fill_cursor_cross(volatile uint32_t *cur, uint32_t size) {
    uint32_t c = size / 2U;
    for (uint32_t y = 0; y < size; y++) {
        for (uint32_t x = 0; x < size; x++) {
            uint32_t px = 0x00000000U;
            int on_h = (y >= c - 1U && y <= c) && (x >= c - 31U && x <= c + 31U);
            int on_v = (x >= c - 1U && x <= c) && (y >= c - 31U && y <= c + 31U);
            int on_box = (x >= c - 3U && x <= c + 2U && y >= c - 3U && y <= c + 2U);
            if (on_h || on_v || on_box) {
                px = 0xFFFF2020U; /* Яркий красный ARGB-курсор (2px линии) */
            }
            cur[(uint64_t)y * size + x] = px;
        }
    }
}

int amdgpu_dce_test_gop_display(amdgpu_device_t *adev) {
    if (!adev || !adev->present || !adev->mmio) return -1;
    if (adev->family != AMDGPU_FAMILY_VI) return -1;

    amdgpu_log_str("[AMDGPU-DCE] === Stage 1: Scanout + PageFlip + VBlank + 128x128 Cursor ===\r\n");

    uint32_t crtc_ctrl = amdgpu_rreg32(adev, mmCRTC_CONTROL);
    uint32_t grph_en   = amdgpu_rreg32(adev, mmGRPH_ENABLE);
    uint32_t h_total   = amdgpu_rreg32(adev, mmCRTC_H_TOTAL);
    uint32_t v_total   = amdgpu_rreg32(adev, mmCRTC_V_TOTAL);
    uint32_t orig_lo   = amdgpu_rreg32(adev, mmGRPH_PRIMARY_SURFACE_ADDRESS);
    uint32_t orig_hi   = amdgpu_rreg32(adev, mmGRPH_PRIMARY_SURFACE_ADDRESS_HIGH);
    uint64_t orig_mc   = ((uint64_t)orig_hi << 32) | (uint64_t)orig_lo;

    int gop_active = ((crtc_ctrl & CRTC_CONTROL__CRTC_MASTER_EN_MASK) != 0U) &&
                     ((grph_en & GRPH_ENABLE__GRPH_ENABLE_MASK) != 0U) &&
                     (h_total != 0U) && (v_total != 0U) && (orig_mc != 0ULL);

    if (!gop_active) {
        amdgpu_log_str("[AMDGPU-DCE] Stage 1c skipped safely: CRTC0/GOP is not active yet.\r\n");
        amdgpu_log_str("[AMDGPU-DCE] Pass GPU_ROM=<rx580.rom> to run-gpu-vfio so OVMF brings up GOP.\r\n");
        return 0;
    }

    uint32_t pitch_px = amdgpu_rreg32(adev, mmGRPH_PITCH);
    uint32_t width    = amdgpu_rreg32(adev, mmGRPH_X_END) - amdgpu_rreg32(adev, mmGRPH_X_START);
    uint32_t height   = amdgpu_rreg32(adev, mmGRPH_Y_END) - amdgpu_rreg32(adev, mmGRPH_Y_START);
    if (width == 0 || height == 0 || pitch_px == 0 || width > 4096U || height > 2160U) {
        amdgpu_log_str("[AMDGPU-DCE] Stage 1c aborted: invalid GOP geometry.\r\n");
        return -1;
    }

    uint64_t fb_bytes = (uint64_t)pitch_px * (uint64_t)height * 4ULL;
    amdgpu_bo_t fb0, fb1, cur_bo;
    const uint32_t cur_size = 128U;
    const uint64_t cur_bytes = (uint64_t)cur_size * (uint64_t)cur_size * 4ULL;
    if (amdgpu_vram_alloc(adev, fb_bytes, 65536ULL, &fb0) != 0 ||
        amdgpu_vram_alloc(adev, fb_bytes, 65536ULL, &fb1) != 0 ||
        amdgpu_vram_alloc(adev, cur_bytes, 65536ULL, &cur_bo) != 0) {
        amdgpu_log_str("[AMDGPU-DCE] Stage 1c aborted: VRAM alloc failed.\r\n");
        return -2;
    }

    if (!fb0.cpu_addr || !fb1.cpu_addr || !cur_bo.cpu_addr) {
        amdgpu_log_str("[AMDGPU-DCE] Stage 1c aborted: BAR0 not CPU-mapped.\r\n");
        amdgpu_vram_free(adev, &fb0);
        amdgpu_vram_free(adev, &fb1);
        amdgpu_vram_free(adev, &cur_bo);
        return -3;
    }

    /* Используем базовый MC-адрес из реального orig_mc (выровненный на 256MB), если MMIO дал ненулевой */
    uint64_t mc_fb_base = (orig_mc & ~((256ULL * 1024ULL * 1024ULL) - 1ULL));
    uint64_t fb0_mc = mc_fb_base + fb0.offset;
    uint64_t fb1_mc = mc_fb_base + fb1.offset;
    uint64_t cur_mc = mc_fb_base + cur_bo.offset;

    amdgpu_log_kv_hex("Stage 1c GOP orig_mc", orig_mc);
    amdgpu_log_kv_hex("Stage 1c fb0_mc", fb0_mc);
    amdgpu_log_kv_hex("Stage 1c fb1_mc", fb1_mc);
    amdgpu_log_kv_hex("Stage 1c cur_mc", cur_mc);

    dce_fill_test_pattern((volatile uint32_t *)fb0.cpu_addr, width, height, pitch_px, 0);
    dce_fill_test_pattern((volatile uint32_t *)fb1.cpu_addr, width, height, pitch_px, 1);
    dce_fill_cursor_cross((volatile uint32_t *)cur_bo.cpu_addr, cur_size);

    dce_flush_vram_range(fb0.cpu_addr, fb_bytes);
    dce_flush_vram_range(fb1.cpu_addr, fb_bytes);
    dce_flush_vram_range(cur_bo.cpu_addr, cur_bytes);

    /* 1. Scanout -> fb0 (тёмно-синий с белой рамкой) */
    int rc0 = amdgpu_dce_page_flip(adev, fb0_mc);
    amdgpu_log_kv_hex("Stage 1g flip fb0 rc", (uint64_t)(uint32_t)rc0);

    /* 2. Включаем аппаратный 128x128 ARGB-курсор в центре экрана (управляется через amdgpu_dce_move_cursor) */
    uint32_t cx = width / 2U;
    uint32_t cy = height / 2U;
    int rcc = amdgpu_dce_set_cursor(adev, cur_mc, cur_size, cur_size, cx, cy);
    amdgpu_log_kv_hex("Stage 1 cursor rc", (uint64_t)(uint32_t)rcc);

    /* 3. Проверка синхронизации по VBlank и одного переключения fb0 -> fb1 */
    int rc_vb = amdgpu_dce_wait_vblank(adev, 5000000U);
    amdgpu_log_kv_hex("Stage 1 vblank rc", (uint64_t)(uint32_t)rc_vb);

    int rc1 = amdgpu_dce_page_flip(adev, fb1_mc);
    amdgpu_log_kv_hex("Stage 1 flip fb1 rc", (uint64_t)(uint32_t)rc1);

    /* Регистрируем активный Scanout+Cursor в глобальном состоянии для привязки мыши */
    if (rc0 == 0 && rc1 == 0 && rcc == 0) {
        g_dce_width = width;
        g_dce_height = height;
        g_dce_active_dev = adev;
        g_dce_scanout_active = 1;

        uint64_t bound_mc = ((uint64_t)amdgpu_rreg32(adev, mmGRPH_PRIMARY_SURFACE_ADDRESS_HIGH) << 32) |
                            (uint64_t)amdgpu_rreg32(adev, mmGRPH_PRIMARY_SURFACE_ADDRESS);
        amdgpu_log_kv_hex("Stage 1 Scanout bound MC", bound_mc);
        amdgpu_log_str("[AMDGPU-DCE] Hardware cursor bound to real mouse (display_manager_move_cursor).\r\n");
    }

    amdgpu_log_str("[AMDGPU-DCE] === Stage 1 Complete ===\r\n");
    return (rc0 == 0 && rc1 == 0 && rcc == 0 && rc_vb == 0) ? 0 : -4;
}
