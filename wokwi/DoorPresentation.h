#ifndef DOOR_PRESENTATION_H
#define DOOR_PRESENTATION_H

/**
 * @file DoorPresentation.h
 * @brief Pure state machine governing door visual/acoustic feedback, roles and decision timeouts.
 */

#include "CommandParser.h"
#include <stdint.h>

enum class DoorPhase : uint8_t {
    Idle,
    WaitingDecision,
    ShowingDecision,
    Maintenance,
    Enrolling
};

struct PresentationFrame {
    bool ledOn;
    RgbColor ledColor;
    const char* headline;
    bool lockShouldOpen;
    uint32_t lockDurationInMilliseconds;
    bool beep;
    BuzzerPattern beepPattern;
};

class DoorPresentation {
private:
    uint32_t accessResultTimeoutInMilliseconds;
    uint32_t decisionFeedbackInMilliseconds;

    DoorMode doorMode;
    DoorPhase doorPhase;

    RgbColor reservedColor;
    bool brokerConnected;

    uint32_t waitStartedTimestamp;
    uint32_t decisionStartedTimestamp;
    bool lastDecisionGranted;

    char customHeadline[65];
    char maintenanceMessage[65];

    bool pendingLockOpen;
    uint32_t pendingLockDuration;
    bool pendingBeep;
    BuzzerPattern pendingBeepPattern;
    uint32_t enrollStartedTimestamp;
    uint32_t enrollDurationInMilliseconds;
    bool registered;
    char unregisteredHeadline[48];
    bool pairingHintActive;
    bool identifying;
    uint32_t identifyStartedTimestamp;
    uint32_t identifyDurationInMilliseconds;

public:
    DoorPresentation(uint32_t accessResultTimeoutInMilliseconds, uint32_t decisionFeedbackInMilliseconds);

    bool onCardRead(uint32_t nowInMilliseconds);
    bool onAccessResult(const NodeCommand& command, uint32_t nowInMilliseconds);
    void onMode(DoorMode mode, bool hasColor, RgbColor color);
    bool onRgb(RgbColor color);
    void onMaintenance(bool active, const char* message);
    void onBrokerSession(bool connected);
    bool onEnroll(bool active, uint32_t durationInMilliseconds, uint32_t nowInMilliseconds);
    bool onEnrollmentCard(uint32_t nowInMilliseconds);
    bool isEnrolling() const;
    void requireRegistration(const char* pairingCode);
    bool isRegistered() const;
    void setRegistration(bool isRegistered, const char* pendingHeadline);
    void onIdentify(uint32_t durationInMilliseconds, uint32_t nowInMilliseconds);
    PresentationFrame tick(uint32_t nowInMilliseconds);

    DoorMode mode() const;
    RgbColor reservedLedColor() const;
    DoorPhase phase() const;
};

#endif // DOOR_PRESENTATION_H
