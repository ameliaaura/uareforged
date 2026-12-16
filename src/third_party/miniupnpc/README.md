# miniupnpc 2.3.3: its XML parser (for the co-op host's router port forwarding)

- Upstream: MiniUPnP project, Thomas Bernard, https://miniupnp.tuxfamily.org/ (source also at
  https://github.com/miniupnp/miniupnp, folder `miniupnpc`). Version: 2.3.3 (`VERSION`).
- Release file: `miniupnpc-2.3.3.tar.gz`, SHA-256
  `d52a0afa614ad6c088cc9ddff1ae7d29c8c595ac5fdd321170a05f41e634bd1a`.
- Licence: BSD-3-Clause, `LICENSE` in this folder (copied unchanged). Every release package carries it under
  `licenses/miniupnpc-2.3.3.txt`.
- Taken, **unchanged**: `LICENSE`, `VERSION`, and the library's small XML parser only: `src/minixml.c` and
  `src/minixml.h`. No file here is modified, so there is no list of modifications.
- Not taken: the search, the HTTP and SOAP code, the description and reply parsers built on top of the XML parser, the
  command-line tools, tests and bindings. The engine's own code does the search on the home link and every request
  with deadlines and size limits, and reads the router's description and replies as an element tree built with this
  parser (`src/net_helper_net.cpp`, `src/net_helper_http.h`, `src/net_helper_upnp.cpp`).
- Built by `src/CMakeLists.txt` (option `UA_UPNP`, on for macOS, Windows and Linux, off for the Quest app) as a static
  library linked into the engine.
