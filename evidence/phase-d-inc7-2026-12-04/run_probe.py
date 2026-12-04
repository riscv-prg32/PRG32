import os, struct, subprocess, sys, time
sys.path.insert(0, '.')
from prg32.usb_protocol import ProtocolClient, open_stream, upload_cartridge, hello, save_list, save_export
work, cart = sys.argv[1], sys.argv[2]
subprocess.run(['cp', 'build-qemu/qemu_flash.bin', f'{work}/qflash.bin'], check=True)
q = subprocess.Popen((os.environ['QEMU_BIN'] + f" -M esp32c3 -m 4M -drive file={work}/qflash.bin,if=mtd,format=raw -drive file=build-qemu/qemu_efuse.bin,if=none,format=raw,id=efuse -global driver=nvram.esp32c3.efuse,property=drive,value=efuse -global driver=timer.esp32c3.timg,property=wdt_disable,value=true -nic user,model=open_eth -display sdl -monitor none -serial tcp:127.0.0.1:5555,server=on,wait=off,nodelay=on").split(), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
try:
    c = None
    t0 = time.time()
    while time.time() - t0 < 60:
        try:
            c = ProtocolClient(open_stream('socket://127.0.0.1:5555', 115200, 2.0), timeout=3.0)
            info = hello(c)
            break
        except (OSError, SystemExit):
            c = None
            time.sleep(1)
    if c is None:
        print('no hello'); sys.exit(1)
    print('firmware abi:', info.get('abi_minor', info.get('cart_abi_minor')), 'capabilities:', info.get('capabilities'))
    r = upload_cartridge(c, sys.argv[3], open(cart, 'rb').read(), 'cart0', 'run')
    print('upload reply:', {k: r.get(k) for k in ('running', 'name', 'slot')})
    time.sleep(8)
    listing = save_list(c)
    print('saves:', listing.get('saves'))
    app = listing['saves'][0]['app']
    data = save_export(c, app, 0)
    print('export bytes:', len(data))
    open(f'{work}/slot0.prg32sav', 'wb').write(data)
finally:
    q.terminate(); q.wait()
