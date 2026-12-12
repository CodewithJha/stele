#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
cat /pps/example
echo -n -p -r -v -s -gt
printf '%s' '-not-an-attribute'
printf '%s\n' '/pps/example/.all'
