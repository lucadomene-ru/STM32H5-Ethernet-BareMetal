/**
 * @file raceup_eth.h
 * @author RaceUP Software Team
 * @brief Header file for the RaceUP Ethernet driver.
 * @version 1.1
 * @date 2026-04-13
 * 
 * @copyright Copyright (c) 2026 RaceUP
 */

#ifndef RACEUP_ETH_H
#define RACEUP_ETH_H

#ifdef __cplusplus
extern "C" {
#endif

#include "stm32h5xx_hal.h"
#include <stdint.h>

/** @defgroup RaceUP_ETH Ethernet Driver
 * @{
 */

#define RACEUP_ETH_MAC_ADDR_LEN     6    /**< MAC Address length in bytes */
#define RACEUP_ETH_MAX_PAYLOAD_LEN  1500 /**< Maximum Ethernet payload size */

/**
 * @brief RaceUP Ethernet IP Information
 */
typedef struct {
    uint8_t ip[4];       /**< IPv4 Address */
    uint8_t netmask[4];  /**< Subnet Mask */
    uint8_t gateway[4];  /**< Default Gateway */
} raceup_eth_ip_info_t;

/**
 * @brief DHCP Client States
 */
typedef enum {
    RACEUP_ETH_DHCP_STATE_OFF = 0,   /**< DHCP disabled */
    RACEUP_ETH_DHCP_STATE_START,     /**< Initial state, send Discover */
    RACEUP_ETH_DHCP_STATE_DISCOVER,  /**< Waiting for Offer */
    RACEUP_ETH_DHCP_STATE_OFFER,     /**< Offer received, send Request */
    RACEUP_ETH_DHCP_STATE_REQUEST,   /**< Waiting for Ack */
    RACEUP_ETH_DHCP_STATE_BOUND      /**< IP assigned successfully */
} raceup_eth_dhcp_state_t;

/**
 * @brief Callback function type for received Ethernet frames
 * @param payload Pointer to the raw Ethernet payload
 * @param len Length of the payload
 * @param src_mac Pointer to the 6-byte source MAC address
 */
typedef void (*raceup_eth_rx_callback_t)(uint8_t *payload, uint16_t len, uint8_t *src_mac);

/* Public Function Prototypes */

/**
 * @brief Initializes the Ethernet peripheral and the PHY (LAN8742).
 * @param mac_addr Pointer to the 6-byte MAC address to assign to the interface.
 * @retval HAL_StatusTypeDef HAL_OK on success.
 */
HAL_StatusTypeDef raceup_eth_init(uint8_t *mac_addr);

/**
 * @brief Background polling function for the Ethernet stack.
 * @note This must be called frequently in the main loop. Handles link state and DHCP.
 */
void raceup_eth_poll(void);

/**
 * @brief Starts the DHCP client to automatically acquire an IP.
 */
void raceup_eth_dhcp_start(void);

/**
 * @brief Transmits a raw Ethernet frame.
 * @param dest_mac Destination MAC address (6 bytes).
 * @param eth_type Ethernet type field (e.g., 0x0800 for IP).
 * @param payload Pointer to the data to transmit.
 * @param payload_len Length of the data.
 * @retval HAL_StatusTypeDef status.
 */
HAL_StatusTypeDef raceup_eth_transmit(uint8_t *dest_mac, uint16_t eth_type, uint8_t *payload, uint16_t payload_len);

/**
 * @brief Sets the user callback for received packets.
 * @param callback User-defined function pointer.
 */
void raceup_eth_set_rx_callback(raceup_eth_rx_callback_t callback);

/**
 * @brief Retrieves the current IP configuration.
 * @param info Pointer to the info structure to be populated.
 */
void raceup_eth_get_ip_info(raceup_eth_ip_info_t *info);

/**
 * @brief Returns the current state of the DHCP client.
 * @retval raceup_eth_dhcp_state_t Current state.
 */
raceup_eth_dhcp_state_t raceup_eth_get_dhcp_state(void);

/**
 * @brief Checks if the physical link is up.
 * @retval uint8_t 1 if link is established, 0 otherwise.
 */
uint8_t raceup_eth_is_link_up(void);

/** @} */

#ifdef __cplusplus
}
#endif

#endif /* RACEUP_ETH_H */
