#!/bin/bash
# Build the thor Silicium UEFI (HakiOS boot manager) in ~/hk/Mu-Silicium.
set -e
cd ~/hk/Mu-Silicium
source ~/mu-venv/bin/activate
pip install -q -r pip-requirements.txt 2>&1 | tail -3
D=Mu_Basecore/BaseTools/Bin/mu_nasm_extdep
if [ ! -e $D/Linux-x86-64/nasm ]; then
	mkdir -p $D/Linux-x86-64
	echo 'version: 20016.1.1' > $D/extdep_state.yaml
	ln -sf /usr/bin/nasm /usr/bin/ndisasm $D/Linux-x86-64/
fi
python3 build_uefi.py -d thor -r ${MODE:-RELEASE} 2>&1 | tail -60
ls -la Build/thorPkg/${MODE:-RELEASE}_CLANGPDB/FV/SILICIUM_UEFI.fd
