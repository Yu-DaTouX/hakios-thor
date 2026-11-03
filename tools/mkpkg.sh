#!/bin/bash
# Make Platforms/Xiaomi/thorPkg from pongPkg (same SoC), thor's own maps/DTB/binaries.
set -e
cd ~/hk/Mu-Silicium/Platforms
P=Xiaomi/thorPkg
S=Nothing/pongPkg
mkdir -p $P
cp $S/DeviceBuild.py $P/
cp $S/pong.fdf $P/thor.fdf
cp $S/pong.dsc $P/thor.dsc
cp $S/pong.dec $P/thor.dec
rm -rf $P/Library && cp -r $S/Library $P/
cd $P
sed -i 's/pongPkg/thorPkg/g; s/"pong"/"thor"/g' DeviceBuild.py
mkdir -p FdtBlob
cp /mnt/e/IOS/thor-preflight/device-tree.dtb FdtBlob/sm8475-xiaomi-thor.dtb
sed -i 's#pongPkg/FdtBlob/sm8475-nothing-pong.dtb#thorPkg/FdtBlob/sm8475-xiaomi-thor.dtb#; s#Binaries/pong/#Binaries/thor/#g' thor.fdf
# dsc
sed -i 's/PLATFORM_NAME                  = pong/PLATFORM_NAME                  = thor/;
        s/B1604F78-DF37-4803-8BC0-BEF397B882B9/7A3C1E52-5B0D-4F7E-9C51-3B8E2D7A1F42/;
        s#Build/pongPkg#Build/thorPkg#; s#pongPkg/pong.fdf#thorPkg/thor.fdf#;
        s/USE_CUSTOM_DISPLAY_DRIVER      = 1/USE_CUSTOM_DISPLAY_DRIVER      = 0/;
        s/SystemManufacturer|"Nothing"/SystemManufacturer|"Xiaomi"/;
        s/SystemModel|"Phone 2"/SystemModel|"12S Ultra"/;
        s/RetailModel|"pong"/RetailModel|"thor"/;
        s/RetailSku|"Phone_2_pong"/RetailSku|"12S_Ultra_thor"/;
        s/BoardModel|"Phone 2"/BoardModel|"12S Ultra"/;
        s/PcdFrameBufferWidth|1080/PcdFrameBufferWidth|1440/;
        s/PcdFrameBufferHeight|2412/PcdFrameBufferHeight|3200/;
        s#pongPkg/Library#thorPkg/Library#g' thor.dsc
grep -n "pong" thor.dsc thor.fdf DeviceBuild.py || true
