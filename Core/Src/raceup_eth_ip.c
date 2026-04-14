/**
 * @file raceup_eth_ip.c
 * @brief Implementation of the RaceUP Bare-Metal IP Stack.
 */

#include "raceup_eth_ip.h"
#include "raceup_eth.h"
#include <string.h>
#include <stdio.h>

extern ETH_HandleTypeDef heth;
static raceup_eth_udp_rx_cb_t udp_cb = NULL;
static uint8_t arp_ip[4] = {0};
static uint8_t arp_mac[6] = {0};

void raceup_eth_ip_init(void) {
    memset(arp_ip, 0, 4);
    memset(arp_mac, 0, 6);
}

void raceup_eth_ip_set_udp_callback(raceup_eth_udp_rx_cb_t callback) { udp_cb = callback; }

uint16_t raceup_eth_ip_checksum(void *data, uint16_t len) {
    uint32_t sum = 0;
    uint16_t *p = (uint16_t *)data;
    while (len > 1) { sum += *p++; len -= 2; }
    if (len) sum += *(uint8_t *)p;
    while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
    return (uint16_t)~sum;
}

static void process_arp(uint8_t *payload, uint16_t len) {
    if (len < sizeof(raceup_eth_arp_hdr_t)) return;
    raceup_eth_arp_hdr_t *arp = (raceup_eth_arp_hdr_t *)payload;
    if (__builtin_bswap16(arp->hw_type) != 1 || __builtin_bswap16(arp->proto_type) != 0x0800) return;
    
    raceup_eth_ip_info_t info;
    raceup_eth_get_ip_info(&info);
    if (raceup_eth_get_dhcp_state() != RACEUP_ETH_DHCP_STATE_BOUND) return;

    if (arp->sender_ip[0] != 0) {
        memcpy(arp_ip, arp->sender_ip, 4);
        memcpy(arp_mac, arp->sender_mac, 6);
    }

    if (__builtin_bswap16(arp->opcode) == 1 && memcmp(arp->target_ip, info.ip, 4) == 0) {
        printf("ARP: Who is %u.%u.%u.%u? ME! Replying...\r\n", info.ip[0], info.ip[1], info.ip[2], info.ip[3]);
        raceup_eth_arp_hdr_t reply;
        reply.hw_type = __builtin_bswap16(1); reply.proto_type = __builtin_bswap16(0x0800);
        reply.hw_len = 6; reply.proto_len = 4; reply.opcode = __builtin_bswap16(2);
        memcpy(reply.sender_mac, heth.Init.MACAddr, 6);
        memcpy(reply.sender_ip, info.ip, 4);
        memcpy(reply.target_mac, arp->sender_mac, 6);
        memcpy(reply.target_ip, arp->sender_ip, 4);
        raceup_eth_transmit(arp->sender_mac, 0x0806, (uint8_t*)&reply, sizeof(reply));
    }
}

static void process_icmp(raceup_eth_ip_hdr_t *ip, uint8_t *payload, uint16_t len, uint8_t *src_mac) {
    if (len < sizeof(raceup_eth_icmp_hdr_t)) return;
    raceup_eth_icmp_hdr_t *icmp = (raceup_eth_icmp_hdr_t *)payload;
    
    if (icmp->type == 8 && icmp->code == 0) {
        printf("ICMP: Ping from %u.%u.%u.%u. Replying...\r\n", ip->src_ip[0], ip->src_ip[1], ip->src_ip[2], ip->src_ip[3]);
        icmp->type = 0; icmp->checksum = 0;
        icmp->checksum = raceup_eth_ip_checksum(payload, len);
        
        raceup_eth_ip_info_t info;
        raceup_eth_get_ip_info(&info);
        
        static uint8_t reply_frame[RACEUP_ETH_MAX_PAYLOAD_LEN] __ALIGNED(32);
        if (len + sizeof(raceup_eth_ip_hdr_t) > RACEUP_ETH_MAX_PAYLOAD_LEN) return;
        
        raceup_eth_ip_hdr_t *reply_ip = (raceup_eth_ip_hdr_t *)reply_frame;
        memcpy(reply_ip, ip, sizeof(raceup_eth_ip_hdr_t));
        memcpy(reply_ip->src_ip, info.ip, 4);
        memcpy(reply_ip->dest_ip, ip->src_ip, 4);
        reply_ip->checksum = 0;
        reply_ip->checksum = raceup_eth_ip_checksum(reply_ip, sizeof(raceup_eth_ip_hdr_t));
        
        memcpy(reply_frame + sizeof(raceup_eth_ip_hdr_t), payload, len);
        raceup_eth_transmit(src_mac, 0x0800, reply_frame, sizeof(raceup_eth_ip_hdr_t) + len);
    }
}

static void process_ip(uint8_t *payload, uint16_t len, uint8_t *src_mac) {
    if (len < sizeof(raceup_eth_ip_hdr_t)) return;
    raceup_eth_ip_hdr_t *ip = (raceup_eth_ip_hdr_t *)payload;
    if ((ip->version_ihl >> 4) != 4) return;
    
    raceup_eth_ip_info_t info;
    raceup_eth_get_ip_info(&info);

    if (raceup_eth_get_dhcp_state() == RACEUP_ETH_DHCP_STATE_BOUND) {
        if (memcmp(ip->dest_ip, info.ip, 4) != 0 && memcmp(ip->dest_ip, (uint8_t[]){255,255,255,255}, 4) != 0) return;
    } else {
        if (memcmp(ip->dest_ip, (uint8_t[]){255,255,255,255}, 4) != 0) return;
    }

    memcpy(arp_ip, ip->src_ip, 4);
    memcpy(arp_mac, src_mac, 6);
    
    uint16_t hlen = (ip->version_ihl & 0x0F) * 4;
    uint16_t tlen = __builtin_bswap16(ip->length);
    if (tlen > len || hlen > tlen) return;
    
    if (ip->protocol == IP_PROTOCOL_ICMP) {
        process_icmp(ip, payload + hlen, tlen - hlen, src_mac);
    } else if (ip->protocol == IP_PROTOCOL_UDP) {
        raceup_eth_udp_hdr_t *udp = (raceup_eth_udp_hdr_t *)(payload + hlen);
        if (udp_cb) {
            udp_cb(ip->src_ip, __builtin_bswap16(udp->src_port), __builtin_bswap16(udp->dest_port), 
                   payload + hlen + sizeof(raceup_eth_udp_hdr_t), __builtin_bswap16(udp->length) - sizeof(raceup_eth_udp_hdr_t));
        }
    }
}

void raceup_eth_ip_process_eth_payload(uint16_t type, uint8_t *p, uint16_t l, uint8_t *m) {
    if (type == 0x0806) process_arp(p, l);
    else if (type == 0x0800) process_ip(p, l, m);
}

HAL_StatusTypeDef raceup_eth_ip_send_udp(uint8_t *dip, uint16_t sp, uint16_t dp, uint8_t *p, uint16_t l) {
    static uint8_t frame[RACEUP_ETH_MAX_PAYLOAD_LEN] __ALIGNED(32);
    raceup_eth_ip_info_t info; raceup_eth_get_ip_info(&info);
    raceup_eth_ip_hdr_t *ip = (raceup_eth_ip_hdr_t *)frame;
    raceup_eth_udp_hdr_t *udp = (raceup_eth_udp_hdr_t *)(frame + sizeof(raceup_eth_ip_hdr_t));
    
    ip->version_ihl = 0x45; ip->tos = 0; ip->length = __builtin_bswap16(sizeof(raceup_eth_ip_hdr_t) + sizeof(raceup_eth_udp_hdr_t) + l);
    ip->id = 0; ip->flags_offset = 0; ip->ttl = 64; ip->protocol = IP_PROTOCOL_UDP;
    
    if (info.ip[0] == 0 && info.ip[1] == 0) {
        uint8_t dummy[4] = {192, 168, 1, 99};
        memcpy(ip->src_ip, dummy, 4);
    } else {
        memcpy(ip->src_ip, info.ip, 4);
    }
    
    memcpy(ip->dest_ip, dip, 4);
    ip->checksum = 0; ip->checksum = raceup_eth_ip_checksum(ip, sizeof(raceup_eth_ip_hdr_t));

    udp->src_port = __builtin_bswap16(sp); udp->dest_port = __builtin_bswap16(dp);
    udp->length = __builtin_bswap16(sizeof(raceup_eth_udp_hdr_t) + l); udp->checksum = 0;
    memcpy(frame + sizeof(raceup_eth_ip_hdr_t) + sizeof(raceup_eth_udp_hdr_t), p, l);

    uint8_t dm[6] = {255,255,255,255,255,255};
    if (dip[0] != 255 && memcmp(arp_ip, dip, 4) == 0) memcpy(dm, arp_mac, 6);
    return raceup_eth_transmit(dm, 0x0800, frame, sizeof(raceup_eth_ip_hdr_t) + sizeof(raceup_eth_udp_hdr_t) + l);
}
