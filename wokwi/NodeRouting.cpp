/**
 * @file NodeRouting.cpp
 * @brief Implements the ownership rules between the entrance and room logical nodes.
 */

#include "NodeRouting.h"

NodeRouting::NodeRouting()
    : registered{false, false},
      roomReserved(false)
{
}

void NodeRouting::onAdopted(LogicalNode node) {
    registered[indexOf(node)] = true;
}

void NodeRouting::onRoomMode(DoorMode mode) {
    roomReserved = mode == DoorMode::Reserved;
}

LogicalNode NodeRouting::dataOwner() const {
    return roomReserved ? LogicalNode::Room : LogicalNode::Entrance;
}

bool NodeRouting::canReportData() const {
    return registered[indexOf(dataOwner())];
}

bool NodeRouting::isRegistered(LogicalNode node) const {
    return registered[indexOf(node)];
}

bool NodeRouting::allRegistered() const {
    for (uint8_t i = 0; i < LOGICAL_NODE_COUNT; ++i) {
        if (!registered[i]) return false;
    }
    return true;
}

bool NodeRouting::isRoomReserved() const {
    return roomReserved;
}

bool NodeRouting::accepts(LogicalNode node, NodeCommandType type) {
    if (type == NodeCommandType::Rgb) {
        return node == LogicalNode::Room;
    }
    return true;
}
