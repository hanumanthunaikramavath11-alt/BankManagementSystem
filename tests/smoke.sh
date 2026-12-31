#!/usr/bin/env bash
set -euo pipefail
app="${1:-./build/bank_app}"
temp="$(mktemp -d)"
trap 'rm -rf "$temp"' EXIT
printf 'staff\nstaff-pass-123\n1\nalice\nalice-pass-123\n2\nalice\nalice-pass-123\n1\n4\n100001\n100.50\n1\n6\n100001\n100002\n20.25\n8\nNeed statement\n0\n2\nstaff\nstaff-pass-123\n10\n1\nApproved in smoke test\n11\n0\n0\n' |
    "$app" --data "$temp/demo.db" > "$temp/output"
for expected in 'Employee created.' 'Customer registered.' 'Opened account #100001' 'Opened account #100002' \
    'Deposit successful.' 'Transfer successful.' 'Submitted request #1' 'Request #1 Approved.' \
    'Users: 2' 'Accounts: 2' 'Transactions: 2'; do
    grep -Fq "$expected" "$temp/output" || { cat "$temp/output"; echo "Missing: $expected"; exit 1; }
done
printf '2\nalice\nalice-pass-123\n2\n9\n0\n0\n' | "$app" --data "$temp/demo.db" > "$temp/reload"
for expected in 'INR 80.25' 'INR 20.25' 'Approved in smoke test'; do
    grep -Fq "$expected" "$temp/reload" || { cat "$temp/reload"; echo "Missing: $expected"; exit 1; }
done
echo "[PASS] CLI customer and employee workflow, database restart"
