/**
 * @file raceup_eth.c
 * @brief Robust RaceUP Ethernet Driver.
 */

#include "raceup_eth.h"
#include "raceup_eth_ip.h"
#include "lan8742.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

/* Private Defines */
#define RACEUP_ETH_RX_BUFFER_NUM        4
#define RACEUP_ETH_RX_BUFFER_SIZE       1536
#define DHCP_SERVER_PORT                6767
#define DHCP_CLIENT_PORT                6868
#define RACEUP_ETH_DHCP_MAX_RETRIES     3
#define DHCP_MAGIC_COOKIE               0x63825363

typedef struct {
    uint8_t op, htype, hlen, hops;
    uint32_t xid;
    uint16_t secs, flags;
    uint8_t ciaddr[4], yiaddr[4], siaddr[4], giaddr[4];
    uint8_t chaddr[16], sname[64], file[128];
    uint32_t magic_cookie;
    uint8_t options[312];
} __attribute__((packed)) raceup_eth_dhcp_msg_t;

typedef struct {
    ETH_BufferTypeDef header;
    uint8_t buffer[RACEUP_ETH_RX_BUFFER_SIZE] __ALIGNED(32);
} raceup_eth_rx_buffer_t;

/* Global Handlers */
ETH_HandleTypeDef heth;
ETH_TxPacketConfigTypeDef TxConfig;
ETH_DMADescTypeDef DMARxDscrTab[ETH_RX_DESC_CNT] __ALIGNED(32);
ETH_DMADescTypeDef DMATxDscrTab[ETH_TX_DESC_CNT] __ALIGNED(32);
lan8742_Object_t LAN8742;

/* Static State */
static raceup_eth_rx_callback_t rx_callback = NULL;
static raceup_eth_rx_buffer_t rx_buffers[RACEUP_ETH_RX_BUFFER_NUM];
static uint8_t rx_buffer_used[RACEUP_ETH_RX_BUFFER_NUM];
static raceup_eth_dhcp_state_t dhcp_state = RACEUP_ETH_DHCP_STATE_OFF;
static raceup_eth_ip_info_t current_ip_info = {0};
static uint32_t dhcp_xid = 0x12345678;
static uint32_t dhcp_timer = 0;
static uint8_t server_ip[4], offered_ip[4], dhcp_retry_count = 0;

static volatile uint8_t tx_busy = 0;
static volatile uint8_t rx_pending = 0;

/* Prototypes */
static void ETH_UpdateLinkState(void);
static void DHCP_ProcessUdpPacket(uint8_t *src_ip, uint16_t src_port, uint16_t dest_port, uint8_t *payload, uint16_t len);
static void DHCP_SendDiscover(void);
static void DHCP_SendRequest(void);

/* PHY IO */
static int32_t PHY_Init(void) { HAL_ETH_SetMDIOClockRange(&heth); return 0; }
static int32_t PHY_Read(uint32_t d, uint32_t r, uint32_t *v) { return (HAL_ETH_ReadPHYRegister(&heth, d, r, v) == HAL_OK) ? 0 : -1; }
static int32_t PHY_Write(uint32_t d, uint32_t r, uint32_t v) { return (HAL_ETH_WritePHYRegister(&heth, d, r, v) == HAL_OK) ? 0 : -1; }
static int32_t PHY_GetTick(void) { return (int32_t)HAL_GetTick(); }
static lan8742_IOCtx_t LAN8742_IOCtx = { .Init = PHY_Init, .DeInit = PHY_Init, .WriteReg = PHY_Write, .ReadReg = PHY_Read, .GetTick = PHY_GetTick };

HAL_StatusTypeDef raceup_eth_init(uint8_t *mac_addr) {
    static uint8_t MACAddr[6];
    memcpy(MACAddr, mac_addr, 6);

    heth.Instance = ETH;
    heth.Init.MACAddr = MACAddr;
    heth.Init.MediaInterface = HAL_ETH_RMII_MODE;
    heth.Init.TxDesc = DMATxDscrTab;
    heth.Init.RxDesc = DMARxDscrTab;
    heth.Init.RxBuffLen = 1524;

    if (HAL_ETH_Init(&heth) != HAL_OK) return HAL_ERROR;

    LAN8742_RegisterBusIO(&LAN8742, &LAN8742_IOCtx);
    LAN8742_Init(&LAN8742);

    memset(&TxConfig, 0, sizeof(ETH_TxPacketConfigTypeDef));
    TxConfig.Attributes = ETH_TX_PACKETS_FEATURES_CSUM | ETH_TX_PACKETS_FEATURES_CRCPAD;
    TxConfig.ChecksumCtrl = ETH_CHECKSUM_IPHDR_PAYLOAD_INSERT_PHDR_CALC;
    TxConfig.CRCPadCtrl = ETH_CRC_PAD_INSERT;

    ETH_UpdateLinkState();
    raceup_eth_ip_init();
    raceup_eth_ip_set_udp_callback(DHCP_ProcessUdpPacket);

    return HAL_OK;
}

void raceup_eth_poll(void) {
    static uint32_t last_link_check = 0;
    uint32_t now = HAL_GetTick();

    if (now - last_link_check > 2000) {
        ETH_UpdateLinkState();
        last_link_check = now;
    }

    /* Process pending RX data in Main Thread */
    if (rx_pending) {
        rx_pending = 0;
        ETH_BufferTypeDef *p;
        while (HAL_ETH_ReadData(&heth, (void**)&p) == HAL_OK) {
            if (p) {
                #if defined (__DCACHE_PRESENT) && (__DCACHE_PRESENT == 1U)
                SCB_InvalidateDCache_by_Addr((uint32_t *)p->buffer, p->len);
                #endif
                raceup_eth_ip_process_eth_payload((p->buffer[12]<<8)|p->buffer[13], &p->buffer[14], p->len-14, &p->buffer[6]);
                if (rx_callback) rx_callback(&p->buffer[14], p->len-14, &p->buffer[6]);
                
                ETH_BufferTypeDef *q = p;
                while (q) {
                    ETH_BufferTypeDef *next = q->next;
                    for (int i=0; i<RACEUP_ETH_RX_BUFFER_NUM; i++)
                        if (rx_buffers[i].buffer == q->buffer) rx_buffer_used[i] = 0;
                    q = next;
                }
            }
        }
    }

    if (!raceup_eth_is_link_up()) {
        if (dhcp_state != RACEUP_ETH_DHCP_STATE_OFF) {
            dhcp_state = RACEUP_ETH_DHCP_STATE_START;
            dhcp_retry_count = 0;
            memset(&current_ip_info, 0, sizeof(current_ip_info));
        }
        return;
    }

    switch (dhcp_state) {
        case RACEUP_ETH_DHCP_STATE_START:
            dhcp_xid++; DHCP_SendDiscover();
            dhcp_state = RACEUP_ETH_DHCP_STATE_DISCOVER; dhcp_timer = now;
            break;
        case RACEUP_ETH_DHCP_STATE_DISCOVER:
            if (now - dhcp_timer > 3000) {
                if (++dhcp_retry_count >= RACEUP_ETH_DHCP_MAX_RETRIES) {
                    current_ip_info.ip[0]=192; current_ip_info.ip[1]=168; current_ip_info.ip[2]=1; current_ip_info.ip[3]=10;
                    current_ip_info.netmask[0]=255; current_ip_info.netmask[1]=255; current_ip_info.netmask[2]=255; current_ip_info.netmask[3]=0;
                    current_ip_info.gateway[0]=192; current_ip_info.gateway[1]=168; current_ip_info.gateway[2]=1; current_ip_info.gateway[3]=1;
                    dhcp_state = RACEUP_ETH_DHCP_STATE_BOUND;
                } else dhcp_state = RACEUP_ETH_DHCP_STATE_START;
            }
            break;
        case RACEUP_ETH_DHCP_STATE_OFFER:
            DHCP_SendRequest(); dhcp_state = RACEUP_ETH_DHCP_STATE_REQUEST; dhcp_timer = now;
            break;
        case RACEUP_ETH_DHCP_STATE_REQUEST:
            if (now - dhcp_timer > 3000) dhcp_state = RACEUP_ETH_DHCP_STATE_START;
            break;
        default: break;
    }
}

HAL_StatusTypeDef raceup_eth_transmit(uint8_t *dest_mac, uint16_t eth_type, uint8_t *payload, uint16_t payload_len) {
    if (!raceup_eth_is_link_up()) return HAL_ERROR;
    
    /* NON-BLOCKING: If DMA is busy, return HAL_BUSY to avoid deadlocks. The IP stack will retry. */
    if (tx_busy) return HAL_BUSY;

    static uint8_t tx_frame_buffer[RACEUP_ETH_MAX_PAYLOAD_LEN + 14] __ALIGNED(32);
    static ETH_BufferTypeDef TxBuffer;

    memcpy(&tx_frame_buffer[0], dest_mac, 6);
    memcpy(&tx_frame_buffer[6], heth.Init.MACAddr, 6);
    tx_frame_buffer[12] = (eth_type >> 8); tx_frame_buffer[13] = (eth_type & 0xFF);
    
    uint16_t len = (payload_len > RACEUP_ETH_MAX_PAYLOAD_LEN) ? RACEUP_ETH_MAX_PAYLOAD_LEN : payload_len;
    memcpy(&tx_frame_buffer[14], payload, len);

    TxBuffer.buffer = tx_frame_buffer; TxBuffer.len = len + 14; TxBuffer.next = NULL;
    TxConfig.TxBuffer = &TxBuffer; TxConfig.Length = len + 14;

    #if defined (__DCACHE_PRESENT) && (__DCACHE_PRESENT == 1U)
    SCB_CleanDCache_by_Addr((uint32_t *)tx_frame_buffer, TxBuffer.len);
    #endif

    tx_busy = 1;
    HAL_StatusTypeDef status = HAL_ETH_Transmit_IT(&heth, &TxConfig);
    if (status != HAL_OK) tx_busy = 0;
    return status;
}

void HAL_ETH_RxCpltCallback(ETH_HandleTypeDef *heth) { rx_pending = 1; }
void HAL_ETH_TxCpltCallback(ETH_HandleTypeDef *heth) { tx_busy = 0; }

static void ETH_UpdateLinkState(void) {
    int32_t PHYLinkState = LAN8742_GetLinkState(&LAN8742);
    if (PHYLinkState <= LAN8742_STATUS_LINK_DOWN) {
        if (heth.gState == HAL_ETH_STATE_STARTED) HAL_ETH_Stop_IT(&heth);
    } else if (heth.gState != HAL_ETH_STATE_STARTED) {
        ETH_MACConfigTypeDef MACConf = {0};
        HAL_ETH_GetMACConfig(&heth, &MACConf);
        switch (PHYLinkState) {
            case LAN8742_STATUS_100MBITS_FULLDUPLEX:
                MACConf.DuplexMode = ETH_FULLDUPLEX_MODE; MACConf.Speed = ETH_SPEED_100M; break;
            case LAN8742_STATUS_100MBITS_HALFDUPLEX:
                MACConf.DuplexMode = ETH_HALFDUPLEX_MODE; MACConf.Speed = ETH_SPEED_100M; break;
            case LAN8742_STATUS_10MBITS_FULLDUPLEX:
                MACConf.DuplexMode = ETH_FULLDUPLEX_MODE; MACConf.Speed = ETH_SPEED_10M; break;
            case LAN8742_STATUS_10MBITS_HALFDUPLEX:
                MACConf.DuplexMode = ETH_HALFDUPLEX_MODE; MACConf.Speed = ETH_SPEED_10M; break;
            default: return;
        }
        HAL_ETH_SetMACConfig(&heth, &MACConf);
        HAL_ETH_Start_IT(&heth);
    }
}

void HAL_ETH_RxAllocateCallback(uint8_t **buff) {
    for (int i=0; i<RACEUP_ETH_RX_BUFFER_NUM; i++) {
        if (!rx_buffer_used[i]) {
            rx_buffer_used[i] = 1;
            rx_buffers[i].header.buffer = rx_buffers[i].buffer;
            rx_buffers[i].header.len = RACEUP_ETH_RX_BUFFER_SIZE;
            rx_buffers[i].header.next = NULL;
            *buff = rx_buffers[i].buffer; return;
        }
    }
    *buff = NULL;
}

void HAL_ETH_RxLinkCallback(void **ps, void **pe, uint8_t *b, uint16_t l) {
    ETH_BufferTypeDef **pps = (ETH_BufferTypeDef **)ps, **ppe = (ETH_BufferTypeDef **)pe;
    for (int i=0; i<RACEUP_ETH_RX_BUFFER_NUM; i++) {
        if (rx_buffers[i].buffer == b) {
            rx_buffers[i].header.next = NULL; rx_buffers[i].header.len = l;
            if (!*pps) *pps = &rx_buffers[i].header; else (*ppe)->next = &rx_buffers[i].header;
            *ppe = &rx_buffers[i].header; return;
        }
    }
}

void raceup_eth_dhcp_start(void) { dhcp_state = RACEUP_ETH_DHCP_STATE_START; dhcp_retry_count = 0; }
uint8_t raceup_eth_is_link_up(void) { return (LAN8742_GetLinkState(&LAN8742) > LAN8742_STATUS_LINK_DOWN); }
void raceup_eth_set_rx_callback(raceup_eth_rx_callback_t cb) { rx_callback = cb; }
void raceup_eth_get_ip_info(raceup_eth_ip_info_t *i) { if(i) memcpy(i, &current_ip_info, sizeof(raceup_eth_ip_info_t)); }
raceup_eth_dhcp_state_t raceup_eth_get_dhcp_state(void) { return dhcp_state; }

static void DHCP_SendDiscover(void) {
    raceup_eth_dhcp_msg_t msg = {0};
    msg.op = 1; msg.htype = 1; msg.hlen = 6; msg.xid = dhcp_xid;
    msg.magic_cookie = __builtin_bswap32(DHCP_MAGIC_COOKIE);
    memcpy(msg.chaddr, heth.Init.MACAddr, 6);
    uint8_t *opt = msg.options;
    *opt++ = 53; *opt++ = 1; *opt++ = 1; *opt++ = 255;
    
    /* Use PC's IP directly to bypass Linux broadcast filtering during test */
    uint8_t target_ip[4] = {192, 168, 1, 1};
    raceup_eth_ip_send_udp(target_ip, DHCP_CLIENT_PORT, DHCP_SERVER_PORT, (uint8_t *)&msg, sizeof(msg));
}

static void DHCP_SendRequest(void) {
    raceup_eth_dhcp_msg_t msg = {0};
    msg.op = 1; msg.htype = 1; msg.hlen = 6; msg.xid = dhcp_xid;
    msg.magic_cookie = __builtin_bswap32(DHCP_MAGIC_COOKIE);
    memcpy(msg.chaddr, heth.Init.MACAddr, 6);
    uint8_t *opt = msg.options;
    *opt++ = 53; *opt++ = 1; *opt++ = 3;
    *opt++ = 50; *opt++ = 4; memcpy(opt, offered_ip, 4); opt += 4;
    *opt++ = 54; *opt++ = 4; memcpy(opt, server_ip, 4); opt += 4;
    *opt++ = 255;
    
    /* Use PC's IP directly */
    uint8_t target_ip[4] = {192, 168, 1, 1};
    raceup_eth_ip_send_udp(target_ip, DHCP_CLIENT_PORT, DHCP_SERVER_PORT, (uint8_t *)&msg, sizeof(msg));
}

static void DHCP_ProcessUdpPacket(uint8_t *sip, uint16_t sp, uint16_t dp, uint8_t *payload, uint16_t len) {
    if (dp != DHCP_CLIENT_PORT || len < 240) return;
    raceup_eth_dhcp_msg_t *dhcp = (raceup_eth_dhcp_msg_t *)payload;
    if (dhcp->xid != dhcp_xid) return;
    uint8_t type = 0, *opt = dhcp->options;
    while (*opt != 255 && opt < dhcp->options + 312) {
        if (*opt == 0) { opt++; continue; }
        uint8_t code = *opt++, opt_len = *opt++;
        if (code == 53) type = *opt;
        else if (code == 1) memcpy(current_ip_info.netmask, opt, 4);
        else if (code == 3) memcpy(current_ip_info.gateway, opt, 4);
        else if (code == 54) memcpy(server_ip, opt, 4);
        opt += opt_len;
    }
    if (type == 2 && dhcp_state == RACEUP_ETH_DHCP_STATE_DISCOVER) {
        memcpy(offered_ip, dhcp->yiaddr, 4); dhcp_state = RACEUP_ETH_DHCP_STATE_OFFER;
    } else if (type == 5 && dhcp_state == RACEUP_ETH_DHCP_STATE_REQUEST) {
        memcpy(current_ip_info.ip, dhcp->yiaddr, 4); dhcp_state = RACEUP_ETH_DHCP_STATE_BOUND;
    }
}
