import socket
import struct
import sys

# --- CONFIGURATION ---
SERVER_IP = "192.168.1.1" 
OFFERED_IP = "192.168.1.55"
SUBNET_MASK = "255.255.255.0"
LISTEN_PORT = 6767
CLIENT_PORT = 6868
# ---------------------

def ip_to_bytes(ip):
    return socket.inet_aton(ip)

def create_packet(msg_type, xid, chaddr):
    op = 2 
    htype = 1 
    hlen = 6
    packet = struct.pack('!BBBBIHH4s4s4s4s16s', op, htype, hlen, 0, xid, 0, 0, b'\x00'*4, ip_to_bytes(OFFERED_IP), ip_to_bytes(SERVER_IP), b'\x00'*4, chaddr)
    packet += b'\x00' * 64 # SNAME
    packet += b'\x00' * 128 # FILE
    packet += struct.pack('!I', 0x63825363) # Magic Cookie
    packet += struct.pack('!BBB', 53, 1, msg_type) 
    packet += struct.pack('!BB4s', 1, 4, ip_to_bytes(SUBNET_MASK))
    packet += struct.pack('!BB4s', 3, 4, ip_to_bytes(SERVER_IP))
    packet += struct.pack('!BB4s', 54, 4, ip_to_bytes(SERVER_IP))
    packet += b'\xff'
    return packet

def run_server():
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    
    print(f"--- Mock Unicast DHCP Server ---")
    print(f"Listening on {SERVER_IP}:{LISTEN_PORT}...")
    
    try:
        sock.bind((SERVER_IP, LISTEN_PORT))
    except Exception as e:
        print(f"FATAL: Could not bind to {SERVER_IP}:{LISTEN_PORT}: {e}")
        print("Make sure your interface has IP 192.168.1.1 assigned.")
        return

    sock.settimeout(1.0)

    while True:
        try:
            data, addr = sock.recvfrom(2048)
            print(f"\n[!] Received {len(data)} bytes from {addr}")
            
            xid = struct.unpack('!I', data[4:8])[0]
            chaddr = data[28:44]
            
            msg_type = 0
            idx = 240
            while idx < len(data) - 2:
                opt_code = data[idx]
                if opt_code == 255: break
                if opt_code == 0: 
                    idx += 1
                    continue
                opt_len = data[idx+1]
                if opt_code == 53:
                    msg_type = data[idx+2]
                    break
                idx += 2 + opt_len

            if msg_type == 1:
                print(f"    - DISCOVER (XID: {hex(xid)}) from {addr[0]}")
                offer = create_packet(2, xid, chaddr)
                sock.sendto(offer, (addr[0], CLIENT_PORT))
                print(f"    - Sent OFFER to {addr[0]}:{CLIENT_PORT}")
            elif msg_type == 3:
                print(f"    - REQUEST (XID: {hex(xid)}) from {addr[0]}")
                ack = create_packet(5, xid, chaddr)
                sock.sendto(ack, (addr[0], CLIENT_PORT))
                print(f"    - Sent ACK to {addr[0]}:{CLIENT_PORT}")
                print(f"    - Handshake Success!")

        except socket.timeout:
            pass
        except KeyboardInterrupt:
            break

if __name__ == "__main__":
    run_server()
