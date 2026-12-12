#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
cat "/pps/services/.notify?notify=7:volume"
cat "/pps/media/.all?deltadir,delta"
echo 'state:json:{"playing":true}' > /pps/media/state
printf '%s\n' '^@server' '*@critical' '%@status.1,1' '\|@status' '+@created' '-@deleted' '#@truncated'
pps -m /pps -p /var/pps
