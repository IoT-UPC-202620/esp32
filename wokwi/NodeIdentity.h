#ifndef NODE_IDENTITY_H
#define NODE_IDENTITY_H

/**
 * @file NodeIdentity.h
 * @brief Node identity derived from the chip MAC: one firmware binary serves every board.
 */

#include <stddef.h>
#include <stdint.h>

class NodeIdentity {
public:
    static constexpr size_t MAC_LENGTH = 6;

private:
    char deviceIdText[24];
    char macText[18];
    char pairingCodeText[5];

public:
    explicit NodeIdentity(const char* deviceIdOverride = "", const char* suffix = "");
    NodeIdentity(const uint8_t mac[MAC_LENGTH], const char* deviceIdOverride, const char* suffix = "");

    [[nodiscard]] const char* deviceId() const { return deviceIdText; }
    [[nodiscard]] const char* mac() const { return macText; }
    [[nodiscard]] const char* pairingCode() const { return pairingCodeText; }

    static uint16_t pairingCodeFor(const uint8_t mac[MAC_LENGTH], const char* suffix = "");

private:
    void build(const uint8_t mac[MAC_LENGTH], const char* deviceIdOverride, const char* suffix);
};

#endif // NODE_IDENTITY_H
