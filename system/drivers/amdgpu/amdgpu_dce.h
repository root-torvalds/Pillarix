#pragma once

#include "amdgpu.h"

#ifdef __cplusplus
extern "C" {
#endif

/* =========================================================================
 * Точные смещения регистров Polaris 10 (GMC 8.1 / DCE 11.2)
 * Источник: официальные заголовки ядра Linux
 *   - drivers/gpu/drm/amd/include/asic_reg/gmc/gmc_8_1_d.h
 *   - drivers/gpu/drm/amd/include/asic_reg/gmc/gmc_8_1_sh_mask.h
 *   - drivers/gpu/drm/amd/include/asic_reg/dce/dce_11_2_d.h
 *   - drivers/gpu/drm/amd/include/asic_reg/dce/dce_11_2_sh_mask.h
 *
 * Ни одного угаданного смещения здесь нет.
 * ========================================================================= */

/* ---- GMC 8.1: размещение VRAM в GPU MC ---- */
#define mmMC_VM_FB_LOCATION                                 0x0809U
#define MC_VM_FB_LOCATION__FB_BASE_MASK                     0x0000FFFFU
#define MC_VM_FB_LOCATION__FB_BASE__SHIFT                   0x0U
#define MC_VM_FB_LOCATION__FB_TOP_MASK                      0xFFFF0000U
#define MC_VM_FB_LOCATION__FB_TOP__SHIFT                    0x10U

/* ---- DCE 11.2: CRTC (базовый инстанс CRTC0) ---- */
#define mmCRTC_H_TOTAL                                      0x1B80U
#define mmCRTC_V_TOTAL                                      0x1B87U
#define mmCRTC_CONTROL                                      0x1B9CU
#define mmCRTC_STATUS                                       0x1BA3U
#define mmCRTC_STATUS_POSITION                              0x1BA4U
#define mmCRTC_UPDATE_LOCK                                  0x1BB5U
#define mmCRTC_DOUBLE_BUFFER_CONTROL                        0x1BB6U

#define CRTC_CONTROL__CRTC_MASTER_EN_MASK                   0x1U
#define CRTC_CONTROL__CRTC_MASTER_EN__SHIFT                 0x0U

/* ---- DCE 11.2: GRPH (primary scanout surface, базовый инстанс) ---- */
#define mmGRPH_ENABLE                                       0x1A00U
#define mmGRPH_CONTROL                                      0x1A01U
#define mmGRPH_PRIMARY_SURFACE_ADDRESS                      0x1A04U
#define mmGRPH_PITCH                                        0x1A06U
#define mmGRPH_PRIMARY_SURFACE_ADDRESS_HIGH                 0x1A07U
#define mmGRPH_X_END                                        0x1A0DU
#define mmGRPH_Y_END                                        0x1A0EU
#define mmGRPH_UPDATE                                       0x1A11U
#define mmGRPH_FLIP_CONTROL                                 0x1A12U

#define GRPH_ENABLE__GRPH_ENABLE_MASK                       0x1U
#define GRPH_ENABLE__GRPH_ENABLE__SHIFT                     0x0U
#define GRPH_UPDATE__GRPH_SURFACE_UPDATE_PENDING_MASK       0x4U
#define GRPH_UPDATE__GRPH_SURFACE_UPDATE_PENDING__SHIFT     0x2U
#define GRPH_FLIP_CONTROL__GRPH_SURFACE_UPDATE_H_RETRACE_EN_MASK  0x1U
#define GRPH_FLIP_CONTROL__GRPH_SURFACE_UPDATE_H_RETRACE_EN__SHIFT 0x0U

/* ---- DCE 11.2: аппаратный курсор (базовый инстанс) ---- */
#define mmCUR_CONTROL                                       0x1A66U
#define mmCUR_SURFACE_ADDRESS                               0x1A67U
#define mmCUR_SIZE                                          0x1A68U
#define mmCUR_SURFACE_ADDRESS_HIGH                          0x1A69U
#define mmCUR_POSITION                                      0x1A6AU
#define mmCUR_HOT_SPOT                                      0x1A6BU
#define mmCUR_UPDATE                                        0x1A6EU

#define CUR_CONTROL__CURSOR_EN_MASK                         0x1U
#define CUR_CONTROL__CURSOR_EN__SHIFT                       0x0U

/* ---- DCE 11.2: DC I2C / DDC (для чтения EDID по HDMI) ---- */
#define mmDC_I2C_CONTROL                                    0x16D4U
#define mmDC_I2C_ARBITRATION                                0x16D5U
#define mmDC_I2C_SW_STATUS                                  0x16D7U

#define mmDC_I2C_DDC1_SPEED                                 0x16DEU
#define mmDC_I2C_DDC1_SETUP                                 0x16DFU
#define mmDC_I2C_DDC2_SPEED                                 0x16E0U
#define mmDC_I2C_DDC2_SETUP                                 0x16E1U
#define mmDC_I2C_DDC3_SPEED                                 0x16E2U
#define mmDC_I2C_DDC3_SETUP                                 0x16E3U
#define mmDC_I2C_DDC4_SPEED                                 0x16E4U
#define mmDC_I2C_DDC4_SETUP                                 0x16E5U
#define mmDC_I2C_DDC5_SPEED                                 0x16E6U
#define mmDC_I2C_DDC5_SETUP                                 0x16E7U
#define mmDC_I2C_DDC6_SPEED                                 0x16E8U
#define mmDC_I2C_DDC6_SETUP                                 0x16E9U

#define mmDC_I2C_TRANSACTION0                               0x16EAU
#define mmDC_I2C_TRANSACTION1                               0x16EBU
#define mmDC_I2C_TRANSACTION2                               0x16ECU
#define mmDC_I2C_TRANSACTION3                               0x16EDU
#define mmDC_I2C_DATA                                       0x16EEU

#define mmDC_I2C_DDCVGA_SPEED                               0x16F0U
#define mmDC_I2C_DDCVGA_SETUP                               0x16F1U

#define DC_I2C_CONTROL__DC_I2C_GO_MASK                      0x1U
#define DC_I2C_CONTROL__DC_I2C_GO__SHIFT                    0x0U
#define DC_I2C_CONTROL__DC_I2C_SOFT_RESET_MASK              0x2U
#define DC_I2C_CONTROL__DC_I2C_SOFT_RESET__SHIFT            0x1U
#define DC_I2C_CONTROL__DC_I2C_SEND_RESET_MASK              0x4U
#define DC_I2C_CONTROL__DC_I2C_SEND_RESET__SHIFT            0x2U
#define DC_I2C_CONTROL__DC_I2C_SW_STATUS_RESET_MASK         0x8U
#define DC_I2C_CONTROL__DC_I2C_SW_STATUS_RESET__SHIFT       0x3U
#define DC_I2C_CONTROL__DC_I2C_DDC_SELECT_MASK              0x700U
#define DC_I2C_CONTROL__DC_I2C_DDC_SELECT__SHIFT            0x8U
#define DC_I2C_CONTROL__DC_I2C_TRANSACTION_COUNT_MASK       0x300000U
#define DC_I2C_CONTROL__DC_I2C_TRANSACTION_COUNT__SHIFT     0x14U
#define DC_I2C_CONTROL__DC_I2C_DBG_REF_SEL_MASK             0x80000000U
#define DC_I2C_CONTROL__DC_I2C_DBG_REF_SEL__SHIFT           0x1FU

#define DC_I2C_SW_STATUS__DC_I2C_SW_STATUS_MASK             0x3U
#define DC_I2C_SW_STATUS__DC_I2C_SW_STATUS__SHIFT           0x0U
#define DC_I2C_SW_STATUS__DC_I2C_SW_DONE_MASK               0x4U
#define DC_I2C_SW_STATUS__DC_I2C_SW_DONE__SHIFT             0x2U
#define DC_I2C_SW_STATUS__DC_I2C_SW_ABORTED_MASK            0x10U
#define DC_I2C_SW_STATUS__DC_I2C_SW_ABORTED__SHIFT          0x4U
#define DC_I2C_SW_STATUS__DC_I2C_SW_TIMEOUT_MASK            0x20U
#define DC_I2C_SW_STATUS__DC_I2C_SW_TIMEOUT__SHIFT          0x5U
#define DC_I2C_SW_STATUS__DC_I2C_SW_INTERRUPTED_MASK        0x40U
#define DC_I2C_SW_STATUS__DC_I2C_SW_INTERRUPTED__SHIFT      0x6U
#define DC_I2C_SW_STATUS__DC_I2C_SW_BUFFER_OVERFLOW_MASK    0x80U
#define DC_I2C_SW_STATUS__DC_I2C_SW_BUFFER_OVERFLOW__SHIFT  0x7U
#define DC_I2C_SW_STATUS__DC_I2C_SW_STOPPED_ON_NACK_MASK    0x100U
#define DC_I2C_SW_STATUS__DC_I2C_SW_STOPPED_ON_NACK__SHIFT  0x8U
#define DC_I2C_SW_STATUS__DC_I2C_SW_NACK0_MASK              0x1000U
#define DC_I2C_SW_STATUS__DC_I2C_SW_NACK0__SHIFT            0xCU
#define DC_I2C_SW_STATUS__DC_I2C_SW_NACK1_MASK              0x2000U
#define DC_I2C_SW_STATUS__DC_I2C_SW_NACK1__SHIFT            0xDU
#define DC_I2C_SW_STATUS__DC_I2C_SW_NACK2_MASK              0x4000U
#define DC_I2C_SW_STATUS__DC_I2C_SW_NACK2__SHIFT            0xEU
#define DC_I2C_SW_STATUS__DC_I2C_SW_NACK3_MASK              0x8000U
#define DC_I2C_SW_STATUS__DC_I2C_SW_NACK3__SHIFT            0xFU
#define DC_I2C_SW_STATUS__DC_I2C_SW_REQ_MASK                0x40000U
#define DC_I2C_SW_STATUS__DC_I2C_SW_REQ__SHIFT              0x12U

/* Снимок состояния одного CRTC (только чтение на Этапе 1a) */
typedef struct {
    uint32_t crtc_control;
    uint32_t crtc_status;
    uint32_t crtc_status_pos;
    uint32_t crtc_h_total;
    uint32_t crtc_v_total;
    uint32_t crtc_update_lock;
    uint32_t crtc_double_buffer_ctrl;

    uint32_t grph_enable;
    uint32_t grph_control;
    uint32_t grph_addr_lo;
    uint32_t grph_addr_hi;
    uint64_t grph_addr_mc;
    uint32_t grph_pitch;
    uint32_t grph_x_end;
    uint32_t grph_y_end;
    uint32_t grph_update;
    uint32_t grph_flip_ctrl;

    uint32_t cur_control;
    uint32_t cur_addr_lo;
    uint32_t cur_addr_hi;
    uint32_t cur_size;
    uint32_t cur_position;
    uint32_t cur_hot_spot;
    uint32_t cur_update;
} amdgpu_dce_crtc_snapshot_t;

/* Снимок состояния DC I2C / DDC (только чтение на Этапе 1a) */
typedef struct {
    uint32_t control;
    uint32_t arbitration;
    uint32_t sw_status;
    uint32_t ddc_speed[6];
    uint32_t ddc_setup[6];
    uint32_t ddcvga_speed;
    uint32_t ddcvga_setup;
} amdgpu_dce_i2c_snapshot_t;

/*
 * Этап 1a: строго READ-ONLY диагностика GMC 8.1 и DCE 11.2 (CRTC0 / GRPH0 / CUR0 / DC_I2C).
 * Не выполняет ни одной записи в регистры видеокарты.
 */
int amdgpu_dce_probe_readonly(amdgpu_device_t *adev);

#ifdef __cplusplus
}
#endif
