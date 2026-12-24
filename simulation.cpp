#include "simulation.hpp"
#include "guy.hpp"
#include "ui.hpp"
#include "input.hpp"
#include "render.hpp"

Simulation::~Simulation() {
    if (!enableCleanup) {
        return;
    }
    gatherEveryone();
    for (auto guy: everyone) {
        // don't try to massage the guys list or opponent pointers, we're deleting everything
        guy->enableCleanup = false;
        delete guy;
    }
}

void Simulation::gatherEveryone(std::vector<Guy*> *vecOutEveryone /* = nullptr */, bool simulationOrder /* = true */)
{
    if (!vecOutEveryone) {
        vecOutEveryone = &everyone;
    }
    vecOutEveryone->clear();

    bool filterOdd = true;
    if (frameCounter & 1) {
        filterOdd = !filterOdd;
    }

    if (simGuys.size() > 1) {
        if (simGuys[0]->getLocked()) {
            filterOdd = false;
        }
        if (simGuys[1]->getLocked()) {
            filterOdd = true;
        }
    }

    for (uint32_t i = 0; i < simGuys.size(); i++) {
        if ((i & 1) == filterOdd && simulationOrder) {
            continue;
        }
        vecOutEveryone->push_back(simGuys[i]);
        for ( auto minion : simGuys[i]->getMinions() ) {
            vecOutEveryone->push_back(minion);
        }
    }

    if (!simulationOrder) return;

    // do it again with it inverted
    filterOdd = !filterOdd;

    for (uint32_t i = 0; i < simGuys.size(); i++) {
        if ((i & 1) == filterOdd) {
            continue;
        }
        vecOutEveryone->push_back(simGuys[i]);
        for ( auto minion : simGuys[i]->getMinions() ) {
            vecOutEveryone->push_back(minion);
        }
    }
}

void Simulation::Clone(Simulation *pOtherSim)
{
    gatherEveryone();

    if (everyone.size() < pOtherSim->everyone.size()) {
        int guysToAllocate = pOtherSim->everyone.size() - everyone.size();
        for (int i = 0; i < guysToAllocate; i++) {
            Guy *newGuy = new Guy;
            everyone.push_back(newGuy);
        }
    }
    if (everyone.size() > pOtherSim->everyone.size()) {
        int guysToFree = everyone.size() - pOtherSim->everyone.size();
        for (int i = 0; i < guysToFree; i++) {
            everyone.back()->enableCleanup = false;
            delete everyone.back();
            everyone.pop_back();
        }
    }

    std::map<int,Guy*> guysByID;
    std::map<Guy*,Guy*> ourGuyByTheirGuy;

    assert(everyone.size() == pOtherSim->everyone.size());

    for (uint64_t i = 0; i < everyone.size(); i++) {
        *everyone[i] = *pOtherSim->everyone[i];
        everyone[i]->setSim(this);
        assert(guysByID.find(everyone[i]->getUniqueID()) == guysByID.end());
        guysByID[everyone[i]->getUniqueID()] = everyone[i];
        ourGuyByTheirGuy[pOtherSim->everyone[i]] = everyone[i];
    }

    for (uint64_t i = 0; i < everyone.size(); i++) {
        everyone[i]->FixRefs(guysByID);
        assert(everyone[i]->getUniqueID() == pOtherSim->everyone[i]->getUniqueID());
    }

    simGuys.clear();
    for (Guy *pGuy : pOtherSim->simGuys) {
        simGuys.push_back(ourGuyByTheirGuy[pGuy]);
    }

    vecGuysToDelete.clear();
    for (Guy *pGuy : pOtherSim->vecGuysToDelete) {
        assert(ourGuyByTheirGuy.find(pGuy) != ourGuyByTheirGuy.end());
        vecGuysToDelete.push_back(ourGuyByTheirGuy[pGuy]);
    }

    guyIDCounter = pOtherSim->guyIDCounter;
    frameCounter = pOtherSim->frameCounter;
    lastFreezeType = pOtherSim->lastFreezeType;
    comboProbe = pOtherSim->comboProbe;
}

void Simulation::CreateGuy(std::string charName, int charVersion, Fixed x, Fixed y, int startDir, color color)
{
    Guy *pNewGuy = new Guy(this, charName, charVersion, x, y, startDir, color);

    if (simGuys.size()) {
        pNewGuy->setOpponent(simGuys[0]);
        if (simGuys.size() == 1) {
            simGuys[0]->setOpponent(pNewGuy);
        }
    }

    simGuys.push_back(pNewGuy);
}

void Simulation::CreateGuyFromDumpedPlayer(nlohmann::json &playerJson, int version)
{
    std::string charName = getCharNameFromID(playerJson["charID"]);
    Fixed posX = Fixed(playerJson["posX"].get<double>());
    Fixed posY = Fixed(playerJson["posY"].get<double>());
    int bitValue = playerJson["bitValue"];
    int charDirection = (bitValue & 1<<7) ? 1 : -1;
    color charColor = {randFloat(), randFloat(), randFloat()};

    CreateGuy(charName, version, posX, posY, charDirection, charColor);
}

void Simulation::CreateGuyFromCharController(CharacterUIController &controller)
{
    std::string charName = charNames[controller.character];

    int version = atoi(charVersions[controller.charVersion]);
    CreateGuy(charName, version, controller.startPosX, Fixed(0), controller.rightSide ? -1 : 1, controller.charColor);

    Guy *pGuy = simGuys[controller.getSimCharSlot()];

    controller.maxStartHealth = pGuy->getCharData()->vitality;
    controller.maxStartGauge = pGuy->getCharData()->gauge;

    if (controller.startHealth == 0) {
        controller.startHealth = controller.maxStartHealth;
    }
    if (controller.startHealth > controller.maxStartHealth) {
        controller.startHealth = controller.maxStartHealth;
    }
    if (controller.startGauge == 0) {
        controller.startGauge = controller.maxStartGauge;
    }
    if (controller.startGauge > controller.maxStartGauge) {
        controller.startGauge = controller.maxStartGauge;
    }
    pGuy->setHealth(controller.startHealth);
    pGuy->setFocus(controller.startFocus);
    pGuy->setGauge(controller.startGauge);
    pGuy->setInfiniteGauge(controller.infiniteGauge);

    pGuy->DoInstantAction(580); // IMM_STAGE_INIT
    pGuy->DoInstantAction(581); // IMM_ROUND_INIT

    if (controller.buffLevel != pGuy->getUniqueParam(0)) {
        pGuy->getUniqueParam(0) = controller.buffLevel;
        if (controller.buffLevel && controller.buffLevel < (int)(pGuy->getCharData()->styles.size())) {
            pGuy->ChangeStyle(controller.buffLevel);
        }
    }
}


bool Simulation::SetupFromGameDump(std::string dumpPath, int version)
{
    gameStateDump = parse_json_file(dumpPath);
    if (gameStateDump == nullptr) {
        return false;
    }

    int i = 0;
    while (i < (int)gameStateDump.size()) {
        if (gameStateDump[i]["playTimer"] != 0 && gameStateDump[i]["players"][0]["actionID"] != 0 &&
            gameStateDump[i+1]["players"][0]["actionFrame"] != 0) {
            break;
        }
        i++;
    }

    if (version == -1) {
        // fall back to latest
        version = atoi(charVersions[charVersionCount - 1]);
    }

    nlohmann::json &players = gameStateDump[i]["players"];
    CreateGuyFromDumpedPlayer(players[0], version);
    CreateGuyFromDumpedPlayer(players[1], version);

    int playerID = 0;
    while (playerID < 2) {
        nlohmann::json &playerJson = players[playerID];
        int actionID = playerJson["actionID"];
        int actionFrame = playerJson["actionFrame"];
        if (actionID == 17) {
            // guile66hit combo has p2 in mid-dash and we don't capture posoffset
            actionID = 1;
            actionFrame = 0;
        }
        simGuys[playerID]->setAction(actionID, actionFrame - 1);
        simGuys[playerID]->setHealth(playerJson["hp"]);
        simGuys[playerID]->setFocus(playerJson.value("driveGauge", maxFocus));
        simGuys[playerID]->setFocusRegenCooldown(-1);
        simGuys[playerID]->setGauge(playerJson.value("superGauge", simGuys[playerID]->getCharData()->gauge));
        playerID++;
    }

    gameStateFrame = i;
    gameStateStartFrame = i;

    if (gameStateDump[i].contains("stageTimer")) {
        frameCounter = gameStateDump[i]["stageTimer"];
    }
    if (gameStateDump[i].contains("randomL")) {
        randomSeed = gameStateDump[i]["randomL"];
    }

    replayingGameStateDump = true;

    return true;
}

void Simulation::SetupReplayRound(nlohmann::json &replayInfo, int round, int version, ReplayDecoder &decoder, const Simulation *prevRoundEnd)
{
    for (int i = 0; i < 2; i++) {
        int fighterID = replayInfo["Fighters"][i]["FighterID"];
        const char *charName = getCharNameFromID(fighterID);
        Fixed startX = (i == 0) ? Fixed(-150.0f) : Fixed(150.0f);
        int startDir = (i == 0) ? 1 : -1;
        CreateGuy(charName, version, startX, Fixed(0), startDir, {0.5f, 0.5f, 0.5f});
    }

    nlohmann::json &roundInfo = replayInfo["RoundInfo"][round];
    randomSeed = roundInfo["RandomSeed"];

    if (prevRoundEnd) {
        for (int p = 0; p < 2; p++) {
            simGuys[p]->setGauge(prevRoundEnd->simGuys[p]->getGauge());
            if (simGuys[p]->getCharData()->flags & (1<<6)) {
                simGuys[p]->getUniqueParam(0) = prevRoundEnd->simGuys[p]->getUniqueParam(0);
            }
            simGuys[p]->ChangeStyle(prevRoundEnd->simGuys[p]->getStyle());
        }
    } else if (round == 0) {
        for (int p = 0; p < 2; p++) {
            simGuys[p]->setGauge(0);
        }
    } else {
        nlohmann::json &prevRoundInfo = replayInfo["RoundInfo"][round - 1];
        for (int p = 0; p < 2; p++) {
            simGuys[p]->setGauge(prevRoundInfo["SAGaugeStart"][p]);
            if (simGuys[p]->getCharData()->flags & (1<<6)) {
                simGuys[p]->getUniqueParam(0) = prevRoundInfo["UniqueParam"][p];
            }
            simGuys[p]->ChangeStyle(prevRoundInfo["StyleNo"][p]);
        }
    }

    for (int p = 0; p < 2; p++) {
        if (round == 0) {
            simGuys[p]->DoInstantAction(580); // IMM_STAGE_INIT
        }
        simGuys[p]->DoInstantAction(581); // IMM_ROUND_INIT
    }

    match = true;
    timerStarted = false;
    pReplayDecoder = &decoder;
    replayRound = round;
    replayingReplay = true;
}

void Simulation::CompareGameStateFixed( Fixed dumpValue, Fixed realValue, int player, int frame, ErrorType errorType, std::string description )
{
    if (dumpValue != realValue)
    {
        float valueDiff = realValue.f() - dumpValue.f();
        int64_t valueDiffData = realValue.data - dumpValue.data;
        std::string dumpValueStr = std::to_string(dumpValue.data) + " / " + std::to_string(dumpValue.f());
        std::string simValueStr = std::to_string(realValue.data) + " / " + std::to_string(realValue.f());
        std::string diffStr = std::to_string(valueDiffData) + " / " + std::to_string(valueDiff);
        std::string headerStr = "E;" + std::to_string(player) + ";" + std::to_string(frame) + ";" + std::to_string(errorType) + ";";
        Log(headerStr + description + " dump: " + dumpValueStr + " sim: " + simValueStr + " diff: " + diffStr);

        replayErrors++;
    }
}

void Simulation::CompareGameStateInt( int64_t dumpValue, int64_t realValue, int player, int frame, ErrorType errorType, std::string description )
{
    if (dumpValue != realValue)
    {
        std::string headerStr = "E;" + std::to_string(player) + ";" + std::to_string(frame) + ";" + std::to_string(errorType) + ";";
        Log(headerStr + description + " dump: " + std::to_string(dumpValue) + " sim: " + std::to_string(realValue));

        replayErrors++;
    }
}

void Simulation::Log(std::string logLine)
{
    if (gameMode != Viewer) {
        fprintf(stderr, "%s\n", logLine.c_str());
    }
    if (logLine.size() >= 2 && logLine[0] == 'E' && logLine[1] == ';') {
        errorLog.push_back(logLine);
    }
}

void Simulation::RunFrame(void) {
    if (!replayingGameStateDump) {
        frameCounter++;
    }

    for (auto guy : vecGuysToDelete) {
        delete guy;
    }
    vecGuysToDelete.clear();

    gatherEveryone();

    for (auto guy : everyone) {
        guy->RunFrame();
    }

    // gather everyone again in case of deletions/additions in RunFrame
    gatherEveryone();

    for (auto guy : everyone) {
        guy->WorldPhysics();
    }
    for (auto guy : everyone) {
        guy->Push(guy->getOpponent());
    }
    for (auto guy : everyone) {
        guy->RunFramePostPush();
    }

    // gather everyone again in case of deletions/additions in RunFramePostPush
    gatherEveryone();

    std::vector<PendingHit> pendingHitList;

    for (auto guy : everyone) {
        guy->CheckHit(guy->getOpponent(), pendingHitList);
    }

    ResolveHits(this, pendingHitList);

    // hits can make guys too
    gatherEveryone();

    if (replayingGameStateDump) {
        int targetDumpFrame = gameStateFrame;

        if (dumpCompareFirstFrame) {
            dumpCompareFirstFrame = false;
        } else {
            nlohmann::json &players = gameStateDump[targetDumpFrame]["players"];
            int i = 0;
            while (i < 2) {
                std::string desc = "player " + std::to_string(i);

                if (!finished && players[i]["hp"] == 0 && players[i]["hp"] == simGuys[i]->getHealth()) {
                    finished = true;
                }

                if (finished) {
                    break;
                }

                // some tests have a first frame from before state reset?
                if (targetDumpFrame > 1) {
                    CompareGameStateFixed(Fixed(players[i]["posX"].get<double>()), simGuys[i]->getPosX(), i, targetDumpFrame, ePos, desc + " pos X");
                    CompareGameStateFixed(Fixed(players[i]["posY"].get<double>()), simGuys[i]->getPosY(), i, targetDumpFrame, ePos, desc + " pos Y");
                }
                Fixed velX, velY, accelX, accelY;
                simGuys[i]->getVel(velX, velY, accelX, accelY);
                CompareGameStateFixed(Fixed(players[i]["velX"].get<double>()), velX, i, targetDumpFrame, eVel, desc + " vel X");
                CompareGameStateFixed(Fixed(players[i]["velY"].get<double>()), velY, i, targetDumpFrame, eVel, desc + " vel Y");
                if (players[i].contains("accelX")) {
                    CompareGameStateFixed(Fixed(players[i]["accelX"].get<double>()), accelX, i, targetDumpFrame, eAccel, desc + " accel X");
                }
                CompareGameStateFixed(Fixed(players[i]["accelY"].get<double>()), accelY, i, targetDumpFrame, eAccel, desc + " accel Y");

                if (players[i].contains("hitVelX")) {
                    CompareGameStateFixed(Fixed(players[i]["hitVelX"].get<double>()), simGuys[i]->getHitVelX(), i, targetDumpFrame, eHitVel, desc + " hitAccel X");
                    CompareGameStateFixed(Fixed(players[i]["hitAccelX"].get<double>()), simGuys[i]->getHitAccelX(), i, targetDumpFrame, eHitAccel, desc + " hitAccel X");
                }

                CompareGameStateInt(players[i]["actionID"], simGuys[i]->getCurrentAction(), i, targetDumpFrame, eActionID, desc + " action ID");
                CompareGameStateInt(players[i]["actionFrame"], simGuys[i]->getCurrentFrame(), i, targetDumpFrame, eActionFrame, desc + " action frame");

                // swap players here, we track combo hits on the opponent
                CompareGameStateInt(players[i]["comboCount"], simGuys[!i]->getComboHits(), i, targetDumpFrame, eComboCount, desc + " combo");

                CompareGameStateInt((players[i]["bitValue"].get<int>() & (1<<7)) ? 1 : -1, simGuys[i]->getDirection(), i, targetDumpFrame, eDirection, desc + " direction");

                if (targetDumpFrame > 0) {
                    nlohmann::json &prevPlayers = gameStateDump[targetDumpFrame-1]["players"];
                    nlohmann::json &firstPlayers = gameStateDump[0]["players"];
                    if (!match && detectTrainingAutoRegen(prevPlayers[i], players[i], firstPlayers[i], "hp", simGuys[i]->getCharData()->vitality)) {
                        simGuys[i]->setHealth(players[i]["hp"]);
                    }
                    if (!match && detectTrainingAutoRegen(prevPlayers[i], players[i], firstPlayers[i], "driveGauge", maxFocus)) {
                        simGuys[i]->guyLog(simGuys[i]->getLogResources(), "focus training refill detected, focus to " + std::to_string(players[i]["driveGauge"].get<int>()) + " was " + std::to_string(simGuys[i]->getFocus()));
                        simGuys[i]->setFocus(players[i]["driveGauge"]);
                        simGuys[i]->setFocusRegenCooldown(-1);
                    }
                    if (!match && detectTrainingAutoRegen(prevPlayers[i], players[i], firstPlayers[i], "superGauge", simGuys[i]->getCharData()->gauge)) {
                        simGuys[i]->setGauge(players[i]["superGauge"]);
                    }
                }

                CompareGameStateInt(players[i]["hp"], simGuys[i]->getHealth(), i, targetDumpFrame, eHealth, desc + " health");
                CompareGameStateInt(players[i]["hitStop"], simGuys[i]->getHitStopForDump(), i, targetDumpFrame, eHitStop, desc + " hitstop");

                if (players[i].contains("driveGauge")) {
                    CompareGameStateInt(players[i]["driveGauge"], simGuys[i]->getFocus(), i, targetDumpFrame, eGauge, desc + " drive gauge");
                    // if (targetDumpFrame < 240 && (targetDumpFrame + 1) < (int)gameStateDump.size()) {
                    //     nlohmann::json &nextPlayers = gameStateDump[targetDumpFrame+1]["players"];
                    //     int driveDiff = nextPlayers[i]["driveGauge"].get<int>() - players[i]["driveGauge"].get<int>();
                    //     if (driveDiff == 40 || driveDiff == 50 || driveDiff == 20 || driveDiff == 25 || driveDiff == 60 || driveDiff == 70) {
                    //         if (!simGuys[i]->getHasFocusRegenCooldowned()) {
                    //             simGuys[i]->setFocusRegenCooldown(1); // start regenning next frame
                    //         }
                    //     }
                    // }
                }
                if (players[i].contains("superGauge")) {
                    CompareGameStateInt(players[i]["superGauge"], simGuys[i]->getGauge(), i, targetDumpFrame, eGauge, desc + " super gauge");
                }

                if (gameMode == Viewer && players[i].contains("driveCooldown")) {
                    CompareGameStateInt(players[i]["driveCooldown"], simGuys[i]->getFocusRegenCoolDown(), i, targetDumpFrame, eFocusRegen, desc + " drive cooldown");
                }

                i++;
            }

            if (gameMode == Viewer && gameStateDump[targetDumpFrame].contains("randomL")) {
                CompareGameStateInt(gameStateDump[targetDumpFrame]["randomL"], randomSeed, 0, targetDumpFrame, eRandomSeed, "random seed");
            }

            gameStateFrame++;
            targetDumpFrame++;
        }

        if (targetDumpFrame >= (int)gameStateDump.size()) {
            replayingGameStateDump = false;
            gameStateFrame = 0;
            frameCounter = 0;
            Log("F;game replay finished, errors: " + std::to_string(replayErrors));
        } else {
            int inputLeft = gameStateDump[targetDumpFrame]["players"][0]["currentInput"];
            int prevInputLeft = 0;
            if (targetDumpFrame > 0) {
                prevInputLeft = gameStateDump[targetDumpFrame-1]["players"][0]["currentInput"];
            }
            inputLeft = addPressBits( inputLeft, prevInputLeft );

            int inputRight = 0;
            // training dumps don't have input for player 2
            if (gameStateDump[targetDumpFrame]["players"][1].contains("currentInput")) {
                inputRight = gameStateDump[targetDumpFrame]["players"][1]["currentInput"];
                int prevInputRight = 0;
                if (targetDumpFrame > 0) {
                    prevInputRight = gameStateDump[targetDumpFrame-1]["players"][1]["currentInput"];
                }
                inputRight = addPressBits( inputRight, prevInputRight );
            }

            simGuys[0]->Input(inputLeft);
            simGuys[1]->Input(inputRight);

            if (gameStateDump[targetDumpFrame].contains("stageTimer")) {
                frameCounter = gameStateDump[targetDumpFrame]["stageTimer"];
            }

            int playTimerSeconds = gameStateDump[targetDumpFrame].value("playTimer", 99);
            int playTimerFrames = gameStateDump[targetDumpFrame].value("playTimerMS", 60);

            if (match && (playTimerSeconds != 99 || (playTimerFrames != 60 && playTimerFrames != 59))) {
                timerStarted = true;
            }
        }
    }

    if (replayingReplay) {
        uint8_t cmd;
        do {
            cmd = pReplayDecoder->DecodeTick();
            if (cmd >= 1 && cmd <= 8) {
                if (cmd == 1) {
                    replayTimerStartFrame = frameCounter + 190;
                    if (replayRound == 0) {
                        // there's an extra frame before player control in round 1
                        replayTimerStartFrame += 1;
                    }
                    pReplayDecoder->inputState[0] = 0;
                    pReplayDecoder->inputState[1] = 0;
                    pReplayDecoder->prevInputState[0] = 0;
                    pReplayDecoder->prevInputState[1] = 0;
                }
                if (cmd == 3) {
                    replayingReplay = false;
                    break;
                }
            }
        } while (cmd >= 1 && cmd <= 8 && !pReplayDecoder->finished);

        if (replayTimerStartFrame >= 0 && frameCounter >= replayTimerStartFrame) {
            timerStarted = true;
            replayTimerStartFrame = -1;
        }

        if (replayingReplay && !pReplayDecoder->finished) {
            int inputLeft = addPressBits(pReplayDecoder->inputState[0], pReplayDecoder->prevInputState[0]);
            int inputRight = addPressBits(pReplayDecoder->inputState[1], pReplayDecoder->prevInputState[1]);

            pReplayDecoder->prevInputState[0] = pReplayDecoder->inputState[0];
            pReplayDecoder->prevInputState[1] = pReplayDecoder->inputState[1];

            simGuys[0]->Input(inputLeft);
            simGuys[1]->Input(inputRight);
        }

        if (pReplayDecoder->finished) {
            replayingReplay = false;
        }
    }
}

void Simulation::AdvanceFrame(void)
{
    for (auto guy : everyone) {
        bool die = !guy->AdvanceFrame();

        if (die) {
            // don't delete guys before other guys might be done with them this frame
            // and also not before the start of next frame so we may still render them
            vecGuysToDelete.push_back(guy);
        }
    }
}

int Simulation::GetRandom(void)
{
    // roll seed forward
    randomSeed = (randomSeed * 5 + 14097) & 0xFFFF;

    // rotated left 9 bits?
    return (((randomSeed << 9) | (randomSeed >> 7)) & 0xFFFF) % 100;
}

void Simulation::Render(float z /* = 0.0 */, bool showDomain)
{
    std::vector<Guy *> everyoneRender;
    gatherEveryone(&everyoneRender, false);
    for (auto guy : everyoneRender) {
        guy->Render(z, showDomain);
    }
}

uint8_t ReplayDecoder::DecodeTick()
{
    if (pos >= (int)inputData.size()) {
        finished = true;
        return 0;
    }

    // advance here
    uint8_t cmd = inputData[pos++];

    // empty tick, no changes
    if (cmd == 0x00) {
        return 0;
    }

    // control cmmand
    if (cmd <= 0x08) {
        return cmd;
    }

    // simple command toggle
    if (cmd >= 0x80) {
        int player = (cmd >> 5) & 1;
        int bitIndex = cmd & 0x1F;
        inputState[player] ^= (1 << bitIndex);
        return 0;
    }

    // raw bytes payload?
    int playerMask = cmd & 0x03;
    int sizeCode = (cmd >> 4) & 0x07;
    int bytesPerPlayer = (sizeCode >= 4) ? (sizeCode - 3) : 1;

    for (int p = 0; p < 2; p++) {
        if (!(playerMask & (1 << p)))
            continue;
        int value = 0;
        for (int b = 0; b < bytesPerPlayer; b++) {
            if (pos < (int)inputData.size()) {
                value |= inputData[pos++] << (b * 8);
            }
        }
        int mask = (1 << (bytesPerPlayer * 8)) - 1;
        inputState[p] = (inputState[p] & ~mask) | value;
    }

    return 0;
}
