#ifndef NODE_ROUTING_H
#define NODE_ROUTING_H

/**
 * @file NodeRouting.h
 * @brief Pure state machine that lets one board act as two logical nodes.
 */

#include "CommandParser.h"
#include <stdint.h>

enum class LogicalNode : uint8_t {
    Entrance = 0,
    Room = 1
};

constexpr uint8_t LOGICAL_NODE_COUNT = 2;

class NodeRouting {
private:
    bool registered[LOGICAL_NODE_COUNT];
    bool roomReserved;

public:
    NodeRouting();

    void onAdopted(LogicalNode node);
    void onRoomMode(DoorMode mode);

    LogicalNode dataOwner() const;
    bool canReportData() const;

    bool isRegistered(LogicalNode node) const;
    bool allRegistered() const;
    bool isRoomReserved() const;

    static bool accepts(LogicalNode node, NodeCommandType type);

    static uint8_t indexOf(LogicalNode node) { return static_cast<uint8_t>(node); }
};

#endif // NODE_ROUTING_H
