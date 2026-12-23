#ifndef CHAROS_NET_NET_H
#define CHAROS_NET_NET_H

#include <stdint.h>

/* Temel ağ yapıları (minimal IP/ARP) */
#define NET_MAC_SIZE 6
#define NET_IP_SIZE  4

struct mac_addr {
    uint8_t addr[NET_MAC_SIZE];
};

struct ip_addr {
    uint8_t addr[NET_IP_SIZE];
};

/* Paket türleri */
#define PKT_ARP_REQ 1
#define PKT_ARP_REPLY 2
#define PKT_IP 3

/* Ağ başlatma */
void net_init(void);
void net_send_packet(const uint8_t* data, int len);
void net_handle_packet(const uint8_t* data, int len);
void net_poll(void);

/* 21A: ICMP echo + UDP (real e1000 üstünde) */
void net_icmp_send(uint32_t dst_ip);
int net_icmp_hit(void);
void net_icmp_reset(void);
int udp_sock_open(uint16_t lport);
int udp_sock_send(int s, uint32_t dst_ip, uint16_t dport, const uint8_t* data, int len);
/* 5.2e: genisletilmis UDP soket API'si */
int udp_sock_recv(int s, uint8_t* out, int max);
int udp_sock_recvfrom(int s, uint8_t* out, int max, uint32_t* sip, uint16_t* sport);
int udp_sock_pending(int s);
void udp_sock_close(int s);
int udp_sock_set_port(int s, uint16_t lport);
int net_selftest(void);

/* 5.2b: TCP için ARP çözümleme kancaları (host order IP) */
int  net_arp_lookup(uint32_t ip, uint8_t mac_out[6]);
void net_arp_request(uint32_t ip);

#endif
