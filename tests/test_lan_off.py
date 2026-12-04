"""
test_lan_off.py - RE5_LAN_OFF=1 (launcher > Configurações > Multiplayer desligado): o host não anuncia nem
responde na rede, então o cliente não acha a sala dele.
Processo 1: host 'Chris' com RE5_LAN_OFF=1. Processo 2: cliente 'Sheva' normal, que tem que NÃO encontrar o lobby
(o teste do cliente termina com erro por não achar). O host também tem que registrar que a LAN está desligada.
"""
import os
import subprocess
import sys
import time


def main():
    exe = sys.argv[1] if len(sys.argv) > 1 else 'build/windows-x64/tests/test_steam_lan.exe'
    if not os.path.isfile(exe):
        print(f"Executável não encontrado: {exe}")
        return 1
    base = os.environ.copy()
    base['RE5_LAN_DISCOVERY_PORT'] = '27035'
    host = dict(base, RE5_PLAYER_NAME='Chris', RE5_LAN_PORT='27040', RE5_STEAM_ID='101', RE5_LAN_OFF='1',
                RE5_LAN_AUTO_ACCEPT='1', RE5_LAN_TIMEOUT_MS='1500')
    client = dict(base, RE5_PLAYER_NAME='Sheva', RE5_LAN_PORT='27041', RE5_STEAM_ID='102')
    ph = subprocess.Popen([exe, '--host'], env=host, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    time.sleep(0.3)
    pc = subprocess.Popen([exe, '--client'], env=client, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    out_c, _ = pc.communicate(timeout=60)
    try:
        out_h, _ = ph.communicate(timeout=60)
    except subprocess.TimeoutExpired:
        ph.kill()
        out_h, _ = ph.communicate()
    out_h = out_h.decode('latin1', errors='ignore')
    if 'Multiplayer LAN desligado' not in out_h:
        print("O host não registrou a LAN desligada:\n" + out_h)
        return 1
    if pc.returncode == 0:
        print("O cliente achou a sala de um host com a LAN desligada:\n" + out_c.decode('latin1', errors='ignore'))
        return 1
    print("SUCESSO: com RE5_LAN_OFF=1 o host ficou invisível para o cliente.")
    return 0


if __name__ == '__main__':
    sys.exit(main())
