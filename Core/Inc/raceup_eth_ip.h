/**
 * @file raceup_eth_ip.h
 * @author RaceUP Software Team
 * @brief Header for the RaceUP Bare-Metal IP Stack.
 * @version 1.1
 * @date 2026-04-13
 */

#ifndef RACEUP_ETH_IP_H
#define RACEUP_ETH_IP_H

#ifdef __cplusplus
extern "C" {
#endif

#include "stm32h5xx_hal.h"
#include <stdint.h>

/** @defgroup RaceUP_IP IP Stack
 * @{
 */

#define IP_PROTOCOL_ICMP 1   /**< ICMP Protocol Number */
#define IP_PROTOCOL_UDP  17  /**< UDP Protocol Number */

/**
 * @brief IPv4 Header Structure
 */
typedef struct {
    uint8_t version_ihl;    /**< Version and Header Length */
    uint8_t tos;            /**< Type of Service */
    uint16_t length;        /**< Total Length */
    uint16_t id;            /**< Identification */
    uint16_t flags_offset;  /**< Flags and Fragment Offset */
    uint8_t ttl;            /**< Time to Live */
    uint8_t protocol;       /**< Protocol (UDP, ICMP, etc.) */
    uint16_t checksum;      /**< Header Checksum */
    uint8_t src_ip[4];      /**< Source IP Address */
    uint8_t dest_ip[4];     /**< Destination IP Address */
} __attribute__((packed)) raceup_eth_ip_hdr_t;

/**
 * @brief UDP Header Structure
 */
typedef struct {
    uint16_t src_port;      /**< Source Port */
    uint16_t dest_port;     /**< Destination Port */
    uint16_t length;        /**< UDP Length */
    uint16_t checksum;      /**< Checksum */
} __attribute__((packed)) raceup_eth_udp_hdr_t;

/**
 * @brief ARP Header Structure
 */
typedef struct {
    uint16_t hw_type;       /**< Hardware Type (1 for Ethernet) */
    uint16_t proto_type;    /**< Protocol Type (0x0800 for IPv4) */
    uint8_t hw_len;         /**< Hardware Address Length (6) */
    uint8_t proto_len;      /**< Protocol Address Length (4) */
    uint16_t opcode;        /**< Opcode (1 for Request, 2 for Reply) */
    uint8_t sender_mac[6];  /**< Sender MAC Address */
    uint8_t sender_ip[4];   /**< Sender IP Address */
    uint8_t target_mac[6];  /**< Target MAC Address */
    uint8_t target_ip[4];   /**< Target IP Address */
} __attribute__((packed)) raceup_eth_arp_hdr_t;

/**
 * @brief ICMP Header Structure
 */
typedef struct {
    uint8_t type;           /**< Message Type (8 for Echo Request) */
    uint8_t code;           /**< Message Code */
    uint16_t checksum;      /**< ICMP Checksum */
    uint16_t id;            /**< Identification */
    uint16_t seq;           /**< Sequence Number */
} __attribute__((packed)) raceup_eth_icmp_hdr_t;

/**
 * @brief Callback for incoming UDP packets
 * @param src_ip Pointer to the source IP address.
 * @param src_port Source port.
 * @param dest_port Destination port.
 * @param payload Pointer to the UDP payload.
 * @param len Length of the payload.
 */
typedef void (*raceup_eth_udp_rx_cb_t)(uint8_t *src_ip, uint16_t src_port, uint16_t dest_port, uint8_t *payload, uint16_t len);

/* Public Function Prototypes */

/**
 * @brief Initializes the IP stack.
 */
void raceup_eth_ip_init(void);

/**
 * @brief Routes an incoming Ethernet payload to the correct protocol handler (ARP, IP).
 * @param eth_type Ethernet type field.
 * @param payload Raw payload after the Ethernet header.
 * @param len Length of the payload.
 * @param src_mac Source MAC address of the frame.
 */
void raceup_eth_ip_process_eth_payload(uint16_t eth_type, uint8_t *payload, uint16_t len, uint8_t *src_mac);

/**
 * @brief Sends a UDP packet.
 * @param dest_ip Destination IPv4 address.
 * @param src_port Source UDP port.
 * @param dest_port Destination UDP port.
 * @param payload Data to send.
 * @param len Data length.
 * @retval HAL_StatusTypeDef status.
 */
HAL_StatusTypeDef raceup_eth_ip_send_udp(uint8_t *dest_ip, uint16_t src_port, uint16_t dest_port, uint8_t *payload, uint16_t len);

/**
 * @brief Sets the callback for incoming UDP traffic.
 * @param callback User callback function.
 */
void raceup_eth_ip_set_udp_callback(raceup_eth_udp_rx_cb_t callback);

/**
 * @brief Standard Internet Checksum calculation.
 * @param data Data to checksum.
 * @param len Length of data.
 * @retval uint16_t Calculated checksum.
 */
uint16_t raceup_eth_ip_checksum(void *data, uint16_t len);

/** @} */

#ifdef __cplusplus
}
#endif

#endif /* RACEUP_ETH_IP_H */
