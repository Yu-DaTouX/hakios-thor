cd ~/hakios-thor
echo "start $(date +%T) nproc=$(nproc)"
make kernel JOBS=$(nproc) > /tmp/kbuild.log 2>&1
echo "exit $? $(date +%T)"
tail -5 /tmp/kbuild.log
grep -n "hakios.fts" /tmp/kbuild.log | head -5
grep -n "error:" /tmp/kbuild.log | head -10
ls -la hakios-kernel
