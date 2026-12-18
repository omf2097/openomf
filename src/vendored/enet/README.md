# ENet (zpl-c fork)

This directory contains a vendored single-header release of **ENet v2.7.3** from the actively maintained `zpl-c/enet` fork:

* **Upstream:** https://github.com/zpl-c/enet
* **Version:** 2.7.3
* **License:** MIT (see `LICENSE.enet`)

## Notes

* `enet.h` is used unmodified from upstream.
* `enet.c` defines `ENET_IMPLEMENTATION` and includes `enet.h` so ENet is compiled as a single translation unit.
* Configured via `cmake-scripts/Dependencies.cmake` with:
  * `ENET_IPV4_ONLY`: Configures ENet to use 4-byte IPv4 addresses (`struct in_addr`) instead of 16-byte dual-stack IPv6 structs.
  * `ENET_FEATURE_ADDRESS_MAPPING`: Uses ENet's modern `getaddrinfo()`/`inet_ntop()` address resolution functions (`*_new`) instead of the legacy `*_old` implementations.
