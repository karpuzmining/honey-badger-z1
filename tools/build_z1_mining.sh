#!/bin/bash
set -euo pipefail

idf.py -B build-z1-mining -DSDKCONFIG=/tmp/sdkconfig.z1_mining_on -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.z1-mining" build

while IFS= read -r expected; do
    grep -Fx "$expected" /tmp/sdkconfig.z1_mining_on
done < sdkconfig.z1-mining
