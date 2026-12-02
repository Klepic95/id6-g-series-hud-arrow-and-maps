#!/bin/sh
# Prints the head unit's SSH target (root@<ip>): $HU_HOST if set, else the first known NBT Evo ENET address that answers SSH.
# Prints nothing (exit 1) when none answers.
if [ -n "${HU_HOST:-}" ]; then echo "$HU_HOST"; exit 0; fi
for ip in 169.254.199.119 169.254.199.99; do
    if ssh-keyscan -T 3 "$ip" 2>/dev/null | grep -q ssh; then echo "root@$ip"; exit 0; fi
done
exit 1
