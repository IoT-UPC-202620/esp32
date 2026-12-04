#include "minitest.h"
#include "devices/NodeRouting.h"
#include "devices/NodeIdentity.h"
#include "devices/DoorPresentation.h"

// ---------------- two identities on one board ----------------

static const uint8_t BOARD_MAC[6] = {0x24, 0x6F, 0x28, 0x3C, 0x71, 0xBF};

TEST(room_identity_appends_the_suffix_to_the_entrance_id) {
    NodeIdentity entrance(BOARD_MAC, "");
    NodeIdentity room(BOARD_MAC, "", "-r");
    ASSERT_STREQ("esp32-3c71bf", entrance.deviceId());
    ASSERT_STREQ("esp32-3c71bf-r", room.deviceId());
    ASSERT_STREQ(entrance.mac(), room.mac());
}

TEST(room_identity_has_its_own_stable_pairing_code) {
    NodeIdentity entrance(BOARD_MAC, "");
    NodeIdentity room(BOARD_MAC, "", "-r");
    NodeIdentity roomAgain(BOARD_MAC, "", "-r");
    ASSERT_TRUE(std::strcmp(entrance.pairingCode(), room.pairingCode()) != 0);
    ASSERT_STREQ(room.pairingCode(), roomAgain.pairingCode());
}

TEST(entrance_pairing_code_is_unchanged_without_suffix) {
    // Boards adopted before the dual-node firmware keep the code they were adopted with
    NodeIdentity entrance(BOARD_MAC, "");
    char expected[8];
    std::snprintf(expected, sizeof(expected), "%04u", static_cast<unsigned>(NodeIdentity::pairingCodeFor(BOARD_MAC)));
    ASSERT_STREQ(expected, entrance.pairingCode());
}

TEST(room_suffix_also_applies_to_an_overridden_id) {
    NodeIdentity room(BOARD_MAC, "esp32-acc-01", "-r");
    ASSERT_STREQ("esp32-acc-01-r", room.deviceId());
}

// ---------------- routing ----------------

TEST(routing_starts_with_both_nodes_unadopted) {
    NodeRouting routing;
    ASSERT_FALSE(routing.isRegistered(LogicalNode::Entrance));
    ASSERT_FALSE(routing.isRegistered(LogicalNode::Room));
    ASSERT_FALSE(routing.canReportData());
    ASSERT_FALSE(routing.allRegistered());
}

TEST(free_room_lets_the_entrance_speak_for_the_board) {
    NodeRouting routing;
    routing.onAdopted(LogicalNode::Entrance);
    routing.onAdopted(LogicalNode::Room);
    routing.onRoomMode(DoorMode::FreeAccess);
    ASSERT_TRUE(routing.dataOwner() == LogicalNode::Entrance);
    ASSERT_TRUE(routing.canReportData());
    ASSERT_TRUE(routing.allRegistered());
}

TEST(reserved_room_takes_over_every_signal) {
    NodeRouting routing;
    routing.onAdopted(LogicalNode::Entrance);
    routing.onAdopted(LogicalNode::Room);
    routing.onRoomMode(DoorMode::Reserved);
    ASSERT_TRUE(routing.dataOwner() == LogicalNode::Room);
    ASSERT_TRUE(routing.isRoomReserved());
}

TEST(ending_the_reservation_hands_signals_back_to_the_entrance) {
    NodeRouting routing;
    routing.onAdopted(LogicalNode::Entrance);
    routing.onAdopted(LogicalNode::Room);
    routing.onRoomMode(DoorMode::Reserved);
    routing.onRoomMode(DoorMode::FreeAccess);
    ASSERT_TRUE(routing.dataOwner() == LogicalNode::Entrance);
    ASSERT_FALSE(routing.isRoomReserved());
}

TEST(entrance_reports_even_if_the_room_is_not_adopted_yet) {
    NodeRouting routing;
    routing.onAdopted(LogicalNode::Entrance);
    ASSERT_TRUE(routing.canReportData());
    ASSERT_FALSE(routing.allRegistered());
}

TEST(only_the_room_node_drives_the_rgb_led) {
    ASSERT_TRUE(NodeRouting::accepts(LogicalNode::Room, NodeCommandType::Rgb));
    ASSERT_FALSE(NodeRouting::accepts(LogicalNode::Entrance, NodeCommandType::Rgb));
    ASSERT_TRUE(NodeRouting::accepts(LogicalNode::Entrance, NodeCommandType::Unlock));
    ASSERT_TRUE(NodeRouting::accepts(LogicalNode::Room, NodeCommandType::AccessResult));
}

// ---------------- presentation driven by the routing ----------------

TEST(pending_pairing_codes_replace_the_idle_dashboard) {
    DoorPresentation presentation(5000, 2000);
    presentation.setRegistration(true, "Sin registrar\nE ok  S 1234");
    PresentationFrame frame = presentation.tick(0);
    ASSERT_TRUE(presentation.isRegistered());
    ASSERT_TRUE(frame.headline != nullptr);
    ASSERT_STREQ("Sin registrar\nE ok  S 1234", frame.headline);
}

TEST(no_pending_codes_shows_the_dashboard) {
    DoorPresentation presentation(5000, 2000);
    presentation.setRegistration(true, "");
    PresentationFrame frame = presentation.tick(0);
    ASSERT_TRUE(frame.headline == nullptr);
}

TEST(unadopted_data_owner_keeps_cards_inert) {
    DoorPresentation presentation(5000, 2000);
    presentation.setRegistration(false, "Sin registrar\nE 1111  S 2222");
    ASSERT_FALSE(presentation.onCardRead(0));
    ASSERT_STREQ("Sin registrar\nE 1111  S 2222", presentation.tick(0).headline);
}
