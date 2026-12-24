#pragma once

#include <string>
#include <vector>

#include "fixed.hpp"
#include "main.hpp"

inline bool detectTrainingAutoRegen(nlohmann::json &prevPlayer, nlohmann::json &curPlayer, nlohmann::json &firstPlayer, const char *field, int maxValue)
{
    if (!curPlayer.contains(field)) {
        return false;
    }
    int prev = prevPlayer[field];
    int cur = curPlayer[field];
    int first = firstPlayer[field];
    return prev != cur && (cur == maxValue || cur == first);
}

class CharacterUIController;

struct ReplayDecoder {
    std::vector<uint8_t> inputData;
    int pos = 0;
    int inputState[2] = {0, 0};
    int prevInputState[2] = {0, 0};
    bool finished = false;

    uint8_t DecodeTick();
};

struct FrameEvent {
    enum Type {
        Hit = 0
    };
    Type type;

    struct HitEventData {
        int targetID;
        float x;
        float y;
        float radius;
        int hitType; // 1 = normal hit, 2 = block
        int seed;
        float dirX;
        float dirY;
    };

    union {
        HitEventData hitEventData;
    };
};

class Simulation {
public:
    ~Simulation();
    void gatherEveryone(std::vector<Guy*> *vecOutEveryone = nullptr, bool simulationOrder = true);
    void Clone(Simulation *pOtherSim);
    void CreateGuy(std::string charName, int charVersion, Fixed x, Fixed y, int startDir, color color);
    void CreateGuyFromDumpedPlayer(nlohmann::json &playerJson, int version);
    void CreateGuyFromCharController(CharacterUIController &controller);

    bool SetupFromGameDump(std::string dumpPath, int version);
    void SetupReplayRound(nlohmann::json &replayInfo, int round, int version, ReplayDecoder &decoder, const Simulation *prevRoundEnd = nullptr);

    enum ErrorType {
        ePos = 0,
        eVel,
        eAccel,
        eHitVel,
        eHitAccel,
        eActionID,
        eActionFrame,
        eComboCount,
        eDirection,
        eHealth,
        eHitStop,
        eGauge,
        eFocusRegen,
        eRandomSeed
    };

    void CompareGameStateFixed( Fixed dumpValue, Fixed realValue, int player, int frame, ErrorType errorType, std::string description );
    void CompareGameStateInt( int64_t dumpValue, int64_t realValue, int player, int frame, ErrorType errorType, std::string description );

    void Log(std::string logLine);

    void RunFrame();
    void AdvanceFrame();
    int GetRandom();
    void Render(float a = 1.0f, bool showDomain = true);
    std::vector<FrameEvent>& getCurrentFrameEvents() { return currentFrameEvents; }

    std::vector<Guy *> everyone;
    int guyIDCounter = 0;
    std::vector<Guy *> simGuys;
    std::vector<Guy *> vecGuysToDelete;

    int frameCounter = 0;
    int lastFreezeType = 0;
    int randomSeed = 0;

    struct {
        int focusGain = 0;
        int gaugeGain = 0;
        int focusDmg = 0;
        int focusSpend = 0;
        int gaugeSpend = 0;
    } comboProbe;

    bool match = false;
    bool finished = false;
    bool timerStarted = false;

    bool replayingGameStateDump = false;
    bool dumpCompareFirstFrame = true;
    nlohmann::json gameStateDump;
    int gameStateFrame = 0;
    int gameStateStartFrame = 0;
    int replayErrors = 0;

    bool replayingReplay = false;
    ReplayDecoder *pReplayDecoder = nullptr;
    int replayTimerStartFrame = -1;
    int replayRound = 0;

    std::vector<FrameEvent> currentFrameEvents;
    std::vector<std::string> errorLog;
    bool enableCleanup = true;
};

struct RecordedFrame {
    Simulation sim;
    std::vector<FrameEvent> events;
};
