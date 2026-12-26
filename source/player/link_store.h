// Windows account-link storage for Plex6. GPL-3.0-or-later.
#pragma once
#include <stddef.h>

// The caller owns the directory. The server ID can be empty before selection.
// Save and clear return 1 on success, 0 on error. Clearing an absent link succeeds.
int link_store_save(const wchar_t *dir, const char *token, const char *server_id, const unsigned char profile[16]);
int link_store_clear(const wchar_t *dir);

// Returns 1 for a link, 0 if absent, -1 on invalid data or I/O failure.
// Buffers are cleared on failure. The caller must erase them after use.
int link_store_load(const wchar_t *dir, char token[2048], char server_id[128], unsigned char profile[16]);
