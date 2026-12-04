#ifndef NODE_ROUTING_H
#define NODE_ROUTING_H

/**
 * @file NodeRouting.h
 * @brief Pure state machine that lets one board act as two logical nodes.
 * @ingroup devices_module
 *
 * The board is registered twice in the platform:
 * - `Entrance`: the main entrance door. Owns every outgoing signal while the room is free
 *   (card reads, temperature and humidity, enrollment).
 * - `Room`: the recreation room door. Owns the RGB LED and the reservations; while it is
 *   RESERVED it owns every outgoing signal instead, so the cloud evaluates cards against the
 *   reservation whitelist and stores the readings under the room.
 *
 * Heartbeats and announces always go out under their own node so that neither node is ever
 * marked offline, and acks go back to the node that received the command.
 */

#include "../gateway/CommandParser.h"
#include <stdint.h>

/**
 * @brief Logical nodes hosted by the board. Values index per-node arrays.
 */
enum class LogicalNode : uint8_t {
    Entrance = 0,
    Room = 1
};

/** @brief Number of logical nodes hosted by the board. */
constexpr uint8_t LOGICAL_NODE_COUNT = 2;

/**
 * @brief Decides which logical node speaks for the board at any moment.
 */
class NodeRouting {
private:
    bool registered[LOGICAL_NODE_COUNT];
    bool roomReserved;

public:
    NodeRouting();

    /** @brief A `mode` arrived for this node: only adopted nodes receive it. */
    void onAdopted(LogicalNode node);

    /** @brief Mode of the room node; RESERVED hands every signal over to the room. */
    void onRoomMode(DoorMode mode);

    /** @brief Node that publishes data now (cards, readings, enrollment). */
    LogicalNode dataOwner() const;

    /** @brief The data owner is adopted, so cards and readings may be reported. */
    bool canReportData() const;

    bool isRegistered(LogicalNode node) const;
    bool allRegistered() const;
    bool isRoomReserved() const;

    /**
     * @brief Whether a command of this type, received by this node, applies to the board.
     * The RGB LED belongs to the room; everything else is shared hardware.
     */
    static bool accepts(LogicalNode node, NodeCommandType type);

    static uint8_t indexOf(LogicalNode node) { return static_cast<uint8_t>(node); }
};

#endif // NODE_ROUTING_H
