#pragma once

#include "json.hpp"
#include <cstring>
#include <deque>
#include <string>
#include <set>

#include "main.hpp"
#include "render.hpp"
#include "input.hpp"
#include "fixed.hpp"
#include "simulation.hpp"
#include "chara.hpp"

const Fixed wallDistance = Fixed(765.0f);
const Fixed projWallDistance = Fixed(800.0f);
const Fixed maxPlayerDistance = Fixed(245.0f);
const Fixed maxProjectileDistance = Fixed(280.0f);
const Fixed maxScreenCenterDisplacement = Fixed(520);

const int maxFocus = 60000;

void ResolveHits(Simulation *pSim, std::vector<PendingHit> &pendingHitList);

class Guy;

struct GuyRef {
    int guyID = -1;
    Guy *pGuy = nullptr;
    GuyRef(Guy* pGuy);
    operator Guy*() const { return pGuy; }
    Guy* operator->() const { return pGuy; }
    GuyRef& operator=(Guy* rhs);

    GuyRef() = default;
    GuyRef(const GuyRef&) = default;
    GuyRef& operator=(const GuyRef&) = default;

    bool operator==(Guy* rhs) { return this->pGuy == rhs; }
    bool operator!=(Guy* rhs) { return this->pGuy != rhs; }
    void FixRef(std::map<int,Guy*> &guysByID) {
        if (guyID != -1) {
            assert(guysByID.find(guyID) != guysByID.end());
            pGuy = guysByID[guyID];
        } else {
            pGuy = nullptr;
        }
    }
    // GuyRef operator=(std::nullptr_t rhs) {
    //     pGuy = nullptr;
    //     guyID = -1;
    // }
};

static const int uniqueParamCount = 5;

class Guy {
public:
    void setOpponent(Guy *pGuy) { pOpponent = pGuy; }
    void setAttacker(Guy *pGuy) { pAttacker = pGuy; }
    void setSim(Simulation *sim) { pSim = sim; }
    Guy *getAttacker() { return pAttacker; }
    Guy *getOpponent() { return pOpponent; }
    Guy *getParent() { return pParent; }
    void FixRefs(std::map<int,Guy*> &guysByID);

    void Input(int input);
    bool RunFrame(bool advancingTime = true);
    void Render(float a = 1.0, bool showDomain = true);
    bool Push(Guy *pOtherGuy);
    void RunFramePostPush(void);
    bool WorldPhysics(bool onlyFloor = false, bool projBoundaries = false, bool allowLanding = true);
    void CheckHit(Guy *pOtherGuy, std::vector<PendingHit> &pendingHitList);
    void ApplyPendingUnlockHit(void);
    bool AdvanceFrame(bool advancingTime = true, bool endHitStopFrame = false, bool endWarudoFrame = false);
    std::string getActionName(int actionID);

    void addHitStop(int w) {
        if (w > pendingHitStop) {
            pendingHitStop = w;
        }
    }

    std::string getName() { return getCharNameFromID(pCharData->charID); }
    std::string getCharacter() { return getCharNameFromID(pCharData->charID); }
    CharacterData *getCharData() { return pCharData; }
    int getVersion() { return pCharData->charVersion; }
    int getUniqueID() { return uniqueID; }
    color getColor() { color ret; ret.r = charColorR; ret.g = charColorG; ret.b = charColorB; return ret; }
    std::deque<std::string> &getLogQueue() { return nc.logQueue; }
    int &getLastLogFrame() { return nc.lastLogFrame; }
    // for opponent direction
    std::vector<GuyRef> &getMinions() { return dc.minions; }
    Fixed getPosX(bool forWall = false) {
        Fixed ret = posX + (posOffsetX*direction);
        if (forWall) {
            ret += bgOffsetX * direction;
        }
        return ret;
    }
    Fixed getPosY() {
        return posY + posOffsetY;
    }
    Fixed getLastPosX(bool forWall = false) { 
        Fixed ret = lastPosX;
        if (forWall) {
            ret += lastBGPlaceX * lastDirection;
        }
        return ret;
    }
    Fixed getLastPosY() { return lastPosY; }
    int getDirection() { return direction.i(); }
    int getInnerDirection() { return innerDirection.i(); }
    int getCurrentInput() { return currentInput; }
    void switchInnerDirection() {
        innerDirection = innerDirection * Fixed(-1);
    }
    void switchDirection() {
        direction = direction * Fixed(-1);
        innerDirection = direction;

        if (inputIgnoresOpponentDirection) {
            // swap l/r in current input
            currentInput = invertDirection(currentInput);
        } else {
            inputSideFlipped = needsTurnaround();
        }

        posOffsetX = posOffsetX * Fixed(-1);
    }

    Fixed getStartPosX() { return startPosX; }
    void setStartPosX( Fixed newPosX ) { startPosX = newPosX; }

    void resetPos() {
        posX = startPosX;
        posY = startPosY;
        lastPosX = posX;
        lastPosY = posY;
        lastBGPlaceX = Fixed(0);

        airborne = false;
        landed = false;
        touchedWall = false;
        startsFalling = false;

        posOffsetX = 0.0f;
        posOffsetY = 0.0f;
        bgOffsetX = 0.0f;
        boneOffsetX = 0.0f;
        velocityX = 0.0f;
        velocityY = 0.0f;
        accelX = 0.0f;
        accelY = 0.0f;
    }
    void setPos( Fixed x, Fixed y) {
        posX = x;
        posY = y;
    }

    void guyLog(bool doLog, std::string logLine);
    //void guyLog(std::string logLine) { guyLog(logErrors, logLine ); }

    bool getLogTransitions() { return logTransitions; }
    void setLogTransitions(bool set) { logTransitions = set; }
    bool getLogTriggers() { return logTriggers; }
    void setLogTriggers(bool set) { logTriggers = set; }
    bool getLogUnknowns() { return logUnknowns; }
    void setLogUnknowns(bool set) { logUnknowns = set; }
    bool getLogHits() { return logHits; }
    void setLogHits(bool set) { logHits = set; }
    bool getLogBranches() { return logBranches; }
    void setLogBranches(bool set) { logBranches = set; }
    bool getLogResources() { return logResources; }
    void setLogResources(bool set) { logResources = set; }
    bool getLogErrors() { return logErrors; }
    void setLogErrors(bool set) { logErrors = set; }

    int getComboHits() { return comboHits; }
    int getRecoveryTiming() { return recoveryTiming; }
    int getJuggleCounter() { return juggleCounter; }
    int getHitStopForDump() { if (pendingHitStop) return pendingHitStop - 1; return std::max(0, hitStop - 1); }
    int getHitStop() { 
        if (ignoreHitStop) {
            return 0;
        }
        return hitStop;
    }
    bool getWarudo() { return warudo || parryFreeze; }
    void tokiYoTomare(int frames = 0, bool onlyProj = false) {
        if (!onlyProj) {
            pendingWarudo = true;
            if (frames) {
                warudoFrames = frames;
            }
        }
        for ( auto minion : dc.minions ) {
            minion->tokiYoTomare(frames);
        }
    }
    bool getIsDown() { return isDown; }
    int getHitStun() { return hitStun; }
    int getComboDamage() { return comboDamage; }
    int getLastDamageScale() { return lastDamageScale; }
    int getLastScalingTriggerID() { return lastScalingTriggerID; }
    int getScalingTriggerID() { return scalingTriggerID; }
    bool getAppliedScaling() { return appliedScaling; }
    std::string getUniqueParamsString() {
        std::string ret;
        for ( int i = 0; i < uniqueParamCount; i++) {
            ret += std::to_string(uniqueParam[i]);
            if (i < uniqueParamCount - 1) {
                ret += ",";
            }
        }
        return ret;
    }
    int &getUniqueParam(int index) { return uniqueParam[index]; }
    int getDebuffTimer() { return debuffTimer; }
    int getStyle() { return styleInstall; }
    int getInstallFrames() { return styleInstallFrames; }
    int getUniqueTimer() { return uniqueTimerCount; }
    int getforcedPoseStatus() { return forcedPoseStatus; }
    int getPoseStatus() {
        if (forcedPoseStatus) {
            return forcedPoseStatus;
        }
        if (airborne) {
            return 3;
        }
        if (crouching) {
            return 2;
        }
        return 1;
    }
    bool getAirborne() { return getPoseStatus() == 3; }
    bool getCrouching() { return getPoseStatus() == 2; }
    int getActionStatus() { return actionStatus; }
    int getJumpStatus() { return jumpStatus; }
    int getLandingAdjust() { return landingAdjust; }

    int getHealth() { return health; }
    void setHealth(int newHealth) { health = newHealth; }
    int getFocus() { return focus; }
    bool getBurnout() { return burnout; }
    int getFocusRegenCoolDown() { return focusRegenCooldown; }
    bool setFocusRegenCooldown(int newCooldown) {
        if (newCooldown == -1 || newCooldown > focusRegenCooldown) {
            focusRegenCooldown = newCooldown;
            return true;
        }
        return false;
    }
    int getGauge() { return gauge; }
    void setFocus(int newFocus, bool clearBurnout = false) {
        focus = newFocus;
        if (focus < 0) {
            focus = 0;
        }
        if (focus == 0) {
            burnout = true;
        }
        if (focus > maxFocus) {
            burnout = false;
            focus = maxFocus;
        }
        if (clearBurnout) {
            burnout = false;
        }
    }
    void setGauge(int newGauge) {
        gauge = newGauge;
        if (gauge < 0) {
            gauge = 0;
        }
        if (gauge > pCharData->gauge) {
            gauge = pCharData->gauge;
        }
    }
    void setInfiniteGauge(bool infiniteGauge) {
        this->infiniteGauge = infiniteGauge;
    }

    bool getProjectile() { return isProjectile; }
    int getProjHitCount() { return projHitCount; }
    int getLimitShotCategory() { return limitShotCategory; }

    void getPushBoxes(std::vector<Box> *pOutPushBoxes, std::vector<RenderBox> *pOutRenderBoxes = nullptr);
    void getHitBoxes(std::vector<HitBox> *pOutHitBoxes, std::vector<RenderBox> *pOutRenderBoxes = nullptr, hitBoxType typeFilter = hitBoxType::none, hitBoxType typeExclude = hitBoxType::none);
    void getUniqueBoxes(std::vector<UniqueBox> *pOutHitBoxes, std::vector<RenderBox> *pOutRenderBoxes = nullptr);
    void getHurtBoxes(std::vector<HurtBox> *pOutHurtBoxes, std::vector<HurtBox> *pOutThrowBoxes = nullptr, std::vector<RenderBox> *pOutRenderBoxes = nullptr);

    int getCurrentAction() { return currentAction; }
    Action *getCurrentActionPtr() { return pCurrentAction; }
    int getCurrentFrame() { return currentFrame; }
    void setAction(int actionID, int actionFrame) {
        currentAction = actionID;
        currentFrame = actionFrame;
        currentFrameFrac = Fixed(actionFrame);
        actionSpeed = Fixed(1);
        actionInitialFrame = -1;
        UpdateActionData();
    }
    bool getIsDrive() { return isDrive; }
    bool getCrouchingDebug() { return crouching; }
    bool getAirborneDebug() { return airborne; }
    Fixed getHitVelX() { return hitVelX; }
    Fixed getHitAccelX() { return hitAccelX; }
    void getPosDebug( Fixed &outPosX, Fixed &outPosY, Fixed &outPosOffsetX, Fixed &outPosOffsetY) {
        outPosX = posX;
        outPosY = posY;
        outPosOffsetX = posOffsetX;
        outPosOffsetY = posOffsetY;
    }
    void getVel( Fixed &outVelX, Fixed &outVelY, Fixed &outAccelX, Fixed &outAccelY) {
        outVelX = velocityX * direction;
        outVelY = velocityY;
        outAccelX = accelX * direction;
        outAccelY = accelY;
    }

    bool enableCleanup = true;

    ~Guy() {
        if (!enableCleanup) {
            return;
        }

        for (auto minion : dc.minions) {
            delete minion;
        }
        dc.minions.clear();

        std::vector<Guy*> *pGuyList = &guys;
        if (pSim) {
            pGuyList = &pSim->simGuys;
        }


        if (pParent) {
            // std erase when
            const auto it = std::remove(pParent->dc.minions.begin(), pParent->dc.minions.end(), this);
            pParent->dc.minions.erase(it, pParent->dc.minions.end());
        } else {
            const auto it = std::remove(pGuyList->begin(), pGuyList->end(), this);
            pGuyList->erase(it, pGuyList->end());
        }

        std::vector<Guy *> everyone;
        for (auto guy : *pGuyList) {
            everyone.push_back(guy);
            for ( auto minion : guy->getMinions() ) {
                everyone.push_back(minion);
            }
        }
        for (auto guy : everyone) {
            if (guy->pOpponent == this) {
                guy->pOpponent = nullptr;
            }
            if (guy->pAttacker == this) {
                guy->pAttacker = nullptr;
            }
        }
    }

    Guy(void) {}

    Guy& operator=(const Guy& other) {
        if (this != &other) {
            std::memcpy(&uniqueID, &other.uniqueID,
                       reinterpret_cast<char*>(&dc) - reinterpret_cast<char*>(&uniqueID));
            dc = other.dc;
        }
        return *this;
    }

    Guy(Simulation *sim, std::string charName, int version, Fixed x, Fixed y, int startDir, color color)
    {
        Initialize();
        pSim = sim;
        uniqueID = pSim->guyIDCounter++;

        posX = startPosX = lastPosX = x;
        posY = startPosY = lastPosY = y;
        direction = startDir;
        innerDirection = direction;
        charColorR = color.r;
        charColorG = color.g;
        charColorB = color.b;

        pCharData = loadCharacter(charName, version);

        Input(0);
    
        UpdateActionData();
        DoInstantAction(581); // IMM_ROUND_INIT - todo find better spot later

        DoTriggers();

        health = pCharData->vitality;
        focus = maxFocus;
        gauge = pCharData->gauge;
    }

    Guy(Guy &parent, Fixed posOffsetX, Fixed posOffsetY, int startAction, int styleID, bool isProj)
    {
        Initialize();
        pSim = parent.pSim;
        uniqueID = pSim->guyIDCounter++;

        direction = parent.direction;
        innerDirection = direction;
        posX = parent.posX + parent.posOffsetX * direction + posOffsetX;
        posY = parent.posY + parent.posOffsetY + posOffsetY;
        lastPosX = posX;
        lastPosY = posY;
        charColorR = parent.charColorR;
        charColorG = parent.charColorG;
        charColorB = parent.charColorB;

        pCharData = parent.pCharData;

        pOpponent = parent.pOpponent;

        currentAction = startAction;
        styleInstall = styleID;

        triggerInstantScale = parent.triggerInstantScale;
        triggerSuperGainScaling = parent.triggerSuperGainScaling;
        scalingTriggerID = parent.scalingTriggerID;
        parentActionIDAtSpawn = parent.currentAction;
        appliedScaling = parent.appliedScaling;
        superAction = parent.superAction;
        superLevel = parent.superLevel;

        isProjectile = isProj;

        projHitCount = -1; // unset yet, is in the first action
        if (parent.pParent) {
            pParent = parent.pParent;
        } else {
            pParent = &parent;
        }

        UpdateActionData();
    }

    std::vector<const char *> &getMoveList() { return pCharData->vecMoveList; }
    std::set<ActionRef> &getFrameTriggers() { return dc.frameTriggers; }
    void setRecordFrameTriggers(bool record, bool lateCancels) { recordFrameTriggers = record; recordLateCancels = lateCancels; }
    int getFrameMeterColorIndex();
    bool canAct() {
        bool a,b,c;
        return canMove(a,b,c);
    }
    //bool couldAct() { return couldMove; }
    bool getFreeMovement() { return freeMovement; }
    bool getLocked() { return locked; }
    ActionRef& getForcedTrigger() { return forcedTrigger; }
    int *getNeutralMovePtr() { return &neutralMove; }
    int *getInputOverridePtr() { return &inputOverride; }
    int *getInputIDPtr() { return &inputID; }
    int *getInputListIDPtr() { return &inputListID; }
    Action* FindMove(int actionID, int styleID);
    AtemiData *findAtemi(int atemiID);
    void ChangeStyle(int newStyleID);
    void DoInstantAction(int actionID);
private:
    void NextAction(bool didTrigger, bool didBranch, bool bElide = false);
    void UpdateActionData(void);
    Box rectToBox(Rect *pRect, Fixed offsetX, Fixed offsetY, int dir);

    void ApplyHitEffect(HitEntry *pHitEffect, Guy *attacker, bool applyHit, bool isGrab, bool isDrive, bool isDomain, bool isTrade = false, bool isClash = false, HurtBox *pHurtBox = nullptr);
    void ApplyHitEffectOnResources(HitEntry *pHitEffect, Guy *attacker, bool applyHit, bool isGrab);
    void ApplyUniqueBoxOps(UniqueBox &box, Guy *src);
    bool ExecuteTrigger(Trigger *pTrigger);

    bool CheckTriggerGroupConditions(int conditionFlag, int stateFlag);
    bool CheckTriggerConditions(Trigger *pTrigger, int fluffFramesBias = 0);

    bool MatchNormalCommandInput(CommandInput *pCommandInput, uint32_t &cursorPos, uint32_t maxSearch, bool needPositiveEdge);
    bool MatchChargeCommandInput(Charge *pCharge, uint32_t &cursorPos, uint32_t maxSearch);
    bool MatchRotateCommandInput(CommandInput *pCommandInput, uint32_t &cursorPos, uint32_t maxSearch);
    bool MatchCommandInput(CommandInput *pCommandInput, uint32_t &cursorPos, uint32_t startSearch, uint32_t maxSearch, bool needPositiveEdge);
    bool MatchCommand(CommandVariant *pVariant, int startInput, uint32_t startCursorPos, uint32_t initialI, uint32_t timedInput = (uint32_t)-1);
    bool MatchInitialInput(Trigger *pTrigger, uint32_t &cursorPos, bool forDefer);
    bool CheckTriggerCommand(Trigger *pTrigger, uint32_t &initialI, bool forDefer);
    void DoTriggers(int fluffFrameBias = 0);

    void DoBranchKey(bool preHit = false);
    bool CheckHitBoxCondition(int conditionFlag);
    void DoStatusKey(bool doSideOp = false);
    void DoSteerKey();
    void DoSteerKeyOperation(Fixed &value, Fixed keyValue, int operationType);
    void DoPlaceKey();
    void DoSwitchKey();
    void DoEventKey(Action *pAction, int frameID, Fixed prevPosOffset = Fixed(0));
    void DoWorldKey();
    void DoLockKey();
    void DoShotKey(Action *pAction, int frameID, bool preHit = false);
    void DoFocusRegen();
    void AdvanceScalingTriggerID();

    void ExitStyle();
    void RevokeStyle();

    void DoReflect();

    bool proxGuard() {
        if (blocking && !hitStun) {
            return true;
        }
        return false;
    }

    bool fluffFrames(int frameBias = 0) {
        if (!subjectToParryRecovery && (currentAction == 482 || nextAction == 482)) {
            return true;
        }
        if (nextAction != -1) {
            return false;
        }
        if (hitStun) {
            return false;
        }
        if (pCurrentAction && pCurrentAction->recoveryEndFrame != -1 && (currentFrame + frameBias) >= pCurrentAction->recoveryEndFrame && nextAction == -1) {
            return true;
        }
        return false;
    }

    bool canMove(bool &outCrouching, bool &forward, bool &backward, int frameBias = 0) {
        bool ret = false;
        int actionCheckCanMove = currentAction;
        if (nextAction != -1 ) {
            actionCheckCanMove = nextAction;
        }
        // todo is action 6 ok here? try a dump fo akuma zanku and trying to move immediately on landing
        bool isStanding = actionCheckCanMove == 1 || actionCheckCanMove == 2;
        bool isTurningAround = actionCheckCanMove == 7 || actionCheckCanMove == 8;
        bool isCrouching = actionCheckCanMove == 4 || actionCheckCanMove == 5;
        forward = actionCheckCanMove == 9 || actionCheckCanMove == 10;
        backward = actionCheckCanMove == 13 || actionCheckCanMove == 14;
        if (isStanding || isCrouching || isTurningAround || actionCheckCanMove == 6 ||
            forward || actionCheckCanMove == 11 ||
            backward || actionCheckCanMove == 15) {
            ret = true;
        }

        if (fluffFrames(frameBias)) {
            ret = true;
        }

        if (pSim->match && !pSim->timerStarted) {
            ret = false;
        }

        if (airborne || posY > 0.0f) {
            ret = false;
        }
        if (hitStun) {
            ret = false;
        }

        if (proxGuard()) {
            ret = false;
        }

        outCrouching = isCrouching;

        return ret;
    }

    bool onLeftWall(bool proj = false) { return getPosX(true) <= (proj ? -projWallDistance : -wallDistance); }
    bool onRightWall(bool proj = false) { return getPosX(true) >= (proj ? projWallDistance : wallDistance); }
    bool onWall(bool proj = false) { return onLeftWall(proj) || onRightWall(proj); }

    bool wasOnLeftWall(bool proj = false) { return getLastPosX(true) <= (proj ? -projWallDistance : -wallDistance); }
    bool wasOnRightWall(bool proj = false) { return getLastPosX(true) >= (proj ? projWallDistance : wallDistance); }
    bool wasOnWall(bool proj = false) { return wasOnLeftWall(proj) || wasOnRightWall(proj); }

    bool conditionOperator(int op, int operand, int threshold, std::string desc);

    bool needsTurnaround(Fixed threshold = Fixed(0), Fixed directionOverride = Fixed(0)) {
        bool turnaround = false;
        Fixed checkDirection = direction;
        if (directionOverride != Fixed(0)) {
            checkDirection = directionOverride;
        }
        if (pOpponent) {
            if ( checkDirection > 0 && getPosX() > pOpponent->getPosX() ) {
                turnaround = true;
            } else if ( checkDirection < 0 && getPosX() < pOpponent->getPosX() ) {
                turnaround = true;
            }
            if (threshold != Fixed(0) && fixAbs(getPosX() - pOpponent->getPosX()) <= threshold) {
                turnaround = false;
            }
        }
        return turnaround;
    }
    bool GetRect(Box &outBox, int rectsPage, int boxID,  Fixed offsetX, Fixed offsetY, int dir);

    void Initialize() {
        uniqueID = -1;
        pOpponent = nullptr;
        neutralMove = 0;
        inputOverride = 0;
        inputID = 0;
        inputListID = 0;
        logTransitions = false;
        logTriggers = false;
        logUnknowns = true;
        logHits = false;
        logBranches = false;
        logResources = false;
        logErrors = true;
        deniedLastBranch = false;
        isProjectile = false;
        spawnedPostHit = false;
        projHitCount = 0;
        projLifeTime = 0;
        projDataInitialized = false;
        die = false;
        limitShotCategory = -1;
        noPush = false;
        obeyHitID = false;
        pParent = nullptr;
        parentActionIDAtSpawn = -1;
        pCharData = nullptr;
        posX = Fixed(0);
        posY = Fixed(0);
        direction = Fixed(1);
        innerDirection = Fixed(1);
        lastDirection = Fixed(1);
        lastPosX = Fixed(0);
        lastPosY = Fixed(0);
        lastBGPlaceX = Fixed(0);
        startPosX = Fixed(0);
        startPosY = Fixed(0);
        airborne = false;
        landed = false;
        landingFlag = false;
        forceLanding = false;
        touchedWall = false;
        screenSplat = false;
        onLeftScreenWall = false;
        onRightScreenWall = false;
        touchedOpponent = false;
        startsFalling = false;
        crouching = false;
        freeMovement = false;
        blocking = false;
        parrying = false;
        successfulParry = false;
        subjectToParryRecovery = false;
        hurtBoxProxGuarded = false;
        positionProxGuarded = false;
        bounced = false;
        didPush = false;
        jumped = false;
        jumpDirection = 0;
        actionDisabledFrames = 0;
        movementDisabledFrames = 0;
        steerDisabledFrames = 0;
        throwProtectionFrames = 0;
        strikeProtectionFrames = 0;
        parryHoldFreebieFrames = 0;
        parryFreeze = 0;
        tumbleFrames = 0;
        couldMove = true;
        didTrigger = false;
        forceCancelAccel = false;
        landingAdjust = 0;
        forcedPoseStatus = 0;
        actionStatus = 0;
        jumpStatus = 0;
        counterState = false;
        punishCounterState = false;
        forceKnockDownState = false;
        throwTechable = false;
        canBlock = false;
        noWallJump = false;
        offsetDoesNotPush = false;
        teleported = false;
        ignoreBodyPush = false;
        bodyPushIntangible = false;
        ignoreScreenPush = false;
        ignoreCornerPushback = false;
        inputIgnoresOpponentDirection = false;
        getBehind = false;
        noAutoTurn = false;
        crossUpProtection = false;
        inputSideFlipped = false;
        noAccelNextFrame = false;
        posOffsetX = Fixed(0);
        posOffsetY = Fixed(0);
        bgOffsetX = Fixed(0);
        boneOffsetX = Fixed(0);
        boneOffsetActive = false;
        cosmeticPlaceActive = false;
        setPlaceX = false;
        setPlaceY = false;
        velocityX = Fixed(0);
        velocityY = Fixed(0);
        accelX = Fixed(0);
        accelY = Fixed(0);
        cancelVelocityX = Fixed(0);
        cancelVelocityY = Fixed(0);
        cancelAccelX = Fixed(0);
        cancelAccelY = Fixed(0);
        cancelInheritVelX = Fixed(0);
        cancelInheritVelY = Fixed(0);
        cancelInheritAccelX = Fixed(0);
        cancelInheritAccelY = Fixed(0);
        homeTargetX = Fixed(0);
        homeTargetY = Fixed(0);
        homeTargetType = 0;
        homeTargetFrame = 0;
        ignoreSteerTypes = 0;
        health = 0;
        recoverableHealth = 0;
        recoverableHealthCooldown = 0;
        focus = 0;
        focusRegenCooldown = 0;
        deferredFocusCost = 0;
        gauge = 0;
        currentAction = 1;
        prevAction = -1;
        nextAction = -1;
        nextActionFrame = -1;
        actionInitialFrame = -1;
        keepPlace = false;
        noPlaceXNextFrame = false;
        noPlaceYNextFrame = false;
        actionSpeed = Fixed(1);
        currentFrameFrac = Fixed(0);
        currentFrame = 0;
        loopCount = 0;
        triggerInstantScale = 0;
        triggerSuperGainScaling = 100;
        actionInstantScale = 0;
        nextActionOpponentAction = false;
        opponentAction = false;
        locked = false;
        hasLooped = false;
        superAction = false;
        superLevel = 0;
        styleInstall = 0;
        styleInstallFrames = 0;
        countingDownInstall = false;
        airActionCounter = 0;
        currentInput = 0;
        currentInputOwnerSpace = 0;
        framesSinceLastInput = 0;
        canHitID = 0;
        uniqueOpsAppliedMask = 0;
        hitThisFrame = false;
        hasBeenBlockedThisFrame = false;
        hitArmorThisFrame = false;
        hitAtemiThisFrame = false;
        punishCounterThisFrame = false;
        grabbedThisFrame = false;
        normalGrabbedThisFrame = false;
        hitStunGrabbedThisFrame = false;
        grabAdjust = false;
        hitThisMove = false;
        hitIDsThisMove = 0;
        touchedIDsThisMove = 0;
        hitCounterThisMove = false;
        hitPunishCounterThisMove = false;
        lastHitCounter = false;
        lastHitPunishCounter = false;
        hasBeenBlockedThisMove = false;
        hasBeenParriedThisMove = false;
        hasBeenPerfectParriedThisMove = false;
        hitArmorThisMove = false;
        hitAtemiThisMove = false;
        prevHitStop = 0;
        hitStop = 0;
        pendingHitStop = 0;
        timeInHitStop = 0;
        hitSpanFrames = 0;
        warudoFrames = 0;
        resetActionDisabledFramesOnTransition = false;
        ignoreHitStop = false;
        wasIgnoreHitStop = false;
        pendingWarudo = false;
        warudo = false;
        tokiWaUgokidasu = false;
        scalingTriggerID = 0;
        appliedScaling = false;
        lastParryFrame = 0;
        lastTriggerInput = 0;
        pLastTrigger = nullptr;
        chainComboMask = 0;
        pAttacker = nullptr;
        hitStun = 0;
        resetHitStunOnLand = false;
        resetHitStunOnTransition = false;
        hitVelX = Fixed(0);
        hitAccelX = Fixed(0);
        pushBackThisFrame = Fixed(0);
        hitReflectVelX = Fixed(0);
        hitReflectAccelX = Fixed(0);
        reflectThisFrame = Fixed(0);
        deferredReflect = false;
        noCounterPush = false;
        beenHitThisFrame = false;
        currentScaling = 0;
        pendingScaling = 0;
        weirdThirdHitPendingScaling = 0;
        driveScaling = false;
        superGainScaling = 100;
        perfectScaling = false;
        parryDriveRush = false;
        driveRushCancel = false;
        comboHits = 0;
        juggleCounter = 0;
        comboDamage = 0;
        lastDamageScale = 0;
        lastScalingTriggerID = 0;
        wasHit = false;
        resetComboCount = false;
        pendingUnlockHit = 0;
        knockDown = false;
        isDown = false;
        knockDownFrameCounter = 0;
        knockDownFrames = 0;
        afterSlideKnockDownFrames = 0;
        splatKnockDownFrames = 0;
        nageKnockdown = false;
        ignorePlace = false;
        recoverForward = false;
        recoverReverse = false;
        noBackRecovery = false;
        frontDamage = false;
        backDamage = false;
        groundBounce = false;
        groundBounceVelX = Fixed(0);
        groundBounceVelY = Fixed(0);
        groundBounceAccelX = Fixed(0);
        groundBounceAccelY = Fixed(0);
        groundSlideVelX = Fixed(0);
        wallBounce = false;
        wallSplat = false;
        wallSplatScaling = false;
        wallSlamScaling = false;
        wallLoopProtection = false;
        stunSplat = false;
        stunned = false;
        tumble = false;
        slide = false;
        wallBounceVelX = Fixed(0);
        wallBounceVelY = Fixed(0);
        wallBounceAccelX = Fixed(0);
        wallBounceAccelY = Fixed(0);
        wallStopped = false;
        wallStopFrames = 0;
        currentArmor = nullptr;
        armorHitsLeft = 0;
        armorThisFrame = false;
        atemiThisFrame = false;
        nullifiedGrabThisFrame = false;
        recoveryTiming = 0;
        recordFrameTriggers = false;
        recordLateCancels = false;
        forcedTrigger = ActionRef(0, 0);
        isDrive = false;
        wasDrive = false;
        charColorR = 1.0;
        charColorG = 1.0;
        charColorB = 1.0;
        for (int i = 0; i < uniqueParamCount; i++) {
            uniqueParam[i] = 0;
        }
        uniqueTimer = false;
        focusRegenCooldownFrozen = false;
        focusRegenCooldownTicking = false;
        burnout = false;
        superAnimation = false;
        superLock = false;
        superFreeze = false;
        superDefrost = false;
        pendingUnlockHitDelayed = false;
        alreadyDeadButDoesNotKnow = false;
        poisoned = false;
        infiniteGauge = false;
        moveStartPos = Fixed(0);
        uniqueTimerCount = 0;
        debuffTimer = 0;
        pCurrentAction = nullptr;
        pSim = nullptr;
        lastHitType = none;
        comboHitTypeMask = 0;
        throwRelease = 0;
    }

    int uniqueID;
    GuyRef pOpponent;

    int neutralMove;

    int inputOverride;
    int inputID;
    int inputListID;

    bool logTransitions : 1;
    bool logTriggers : 1;
    bool logUnknowns : 1;
    bool logHits : 1;
    bool logBranches : 1;
    bool logResources : 1;
    bool logErrors : 1;
    bool deniedLastBranch : 1;
    bool isProjectile : 1;
    bool spawnedPostHit : 1;
    bool projDataInitialized : 1;
    bool die : 1;
    bool noPush : 1;
    bool obeyHitID : 1;
    bool airborne : 1;
    bool landed : 1;
    bool landingFlag : 1;
    bool forceLanding : 1;
    bool touchedWall : 1;
    bool screenSplat : 1;
    bool onLeftScreenWall : 1;
    bool onRightScreenWall : 1;
    bool touchedOpponent : 1;
    bool startsFalling : 1;
    bool crouching : 1;
    bool freeMovement : 1;
    bool blocking : 1;
    bool parrying : 1;
    bool successfulParry : 1;
    bool subjectToParryRecovery : 1;
    bool hurtBoxProxGuarded : 1;
    bool positionProxGuarded : 1;
    bool bounced : 1;
    bool didPush : 1;
    bool jumped : 1;
    bool couldMove : 1;
    bool didTrigger : 1;
    bool forceCancelAccel : 1;
    bool counterState : 1;
    bool punishCounterState : 1;
    bool forceKnockDownState : 1;
    bool throwTechable : 1;
    bool canBlock : 1;
    bool noWallJump : 1;
    bool offsetDoesNotPush : 1;
    bool teleported : 1;
    bool ignoreBodyPush : 1;
    bool bodyPushIntangible : 1;
    bool ignoreScreenPush : 1;
    bool ignoreCornerPushback : 1;
    bool inputIgnoresOpponentDirection : 1;
    bool getBehind : 1;
    bool noAutoTurn : 1;
    bool crossUpProtection : 1;
    bool inputSideFlipped : 1;
    bool noAccelNextFrame : 1;
    bool setPlaceX : 1;
    bool setPlaceY : 1;
    bool boneOffsetActive : 1;
    bool cosmeticPlaceActive : 1;
    bool keepPlace : 1;
    bool noPlaceXNextFrame : 1;
    bool noPlaceYNextFrame : 1;
    bool nextActionOpponentAction : 1;
    bool opponentAction : 1;
    bool locked : 1;
    bool hasLooped : 1;
    bool superAction : 1;
    bool hitThisFrame : 1;
    bool hasBeenBlockedThisFrame : 1;
    bool hasBeenParriedThisFrame : 1;
    bool hasBeenPerfectParriedThisFrame : 1;
    bool hitArmorThisFrame : 1;
    bool hitAtemiThisFrame : 1;
    bool punishCounterThisFrame : 1;
    bool grabbedThisFrame : 1;
    bool normalGrabbedThisFrame : 1;
    bool hitStunGrabbedThisFrame : 1;
    bool grabAdjust : 1;
    bool hitThisMove : 1;
    bool hitCounterThisMove : 1;
    bool hitPunishCounterThisMove : 1;
    bool lastHitCounter : 1;
    bool lastHitPunishCounter : 1;
    bool hasBeenBlockedThisMove : 1;
    bool hasBeenParriedThisMove : 1;
    bool hasBeenPerfectParriedThisMove : 1;
    bool hitArmorThisMove : 1;
    bool hitAtemiThisMove : 1;
    bool countingDownInstall : 1;
    bool resetActionDisabledFramesOnTransition : 1;
    bool ignoreHitStop : 1;
    bool wasIgnoreHitStop : 1;
    bool pendingWarudo : 1;
    bool warudo : 1;
    bool tokiWaUgokidasu : 1;
    bool resetHitStunOnLand : 1;
    bool resetHitStunOnTransition : 1;
    bool deferredReflect : 1;
    bool noCounterPush : 1;
    bool beenHitThisFrame : 1;
    bool driveScaling : 1;
    bool perfectScaling : 1;
    bool parryDriveRush : 1;
    bool driveRushCancel : 1;
    bool wasHit : 1;
    bool resetComboCount : 1;
    bool knockDown : 1;
    bool isDown : 1;
    bool nageKnockdown : 1;
    bool ignorePlace : 1;
    bool recoverForward : 1;
    bool recoverReverse : 1;
    bool noBackRecovery : 1;
    bool frontDamage : 1;
    bool backDamage : 1;
    bool wallBounce : 1;
    bool wallSplat : 1;
    bool wallSplatScaling : 1; // not to be confused with wallSlamScaling
    bool wallSlamScaling : 1; // not to be confused with wallSplatScaling
    bool wallLoopProtection : 1;
    bool stunSplat : 1;
    bool stunned : 1;
    bool tumble : 1;
    bool slide : 1;
    bool groundBounce : 1;
    bool wallStopped : 1;
    bool armorThisFrame : 1;
    bool atemiThisFrame : 1;
    bool nullifiedGrabThisFrame : 1;
    bool recordFrameTriggers : 1;
    bool recordLateCancels : 1;
    bool isDrive : 1;
    bool wasDrive : 1;
    bool uniqueTimer : 1;
    bool focusRegenCooldownFrozen : 1;
    bool focusRegenCooldownTicking : 1;
    bool burnout : 1;
    bool superAnimation : 1;
    bool superLock : 1;
    bool superFreeze : 1;
    bool superDefrost : 1;
    bool pendingUnlockHitDelayed : 1;
    bool appliedScaling : 1;
    bool alreadyDeadButDoesNotKnow : 1;
    bool poisoned : 1;
    bool infiniteGauge : 1;

    int8_t projHitCount;
    int8_t limitShotCategory;
    uint16_t projLifeTime;

    GuyRef pParent;
    int16_t parentActionIDAtSpawn;

    CharacterData *pCharData;

    Fixed posX;
    Fixed posY;
    Fixed direction;
    Fixed innerDirection; // ??
    Fixed lastDirection;

    Fixed lastPosX;
    Fixed lastPosY;
    Fixed lastBGPlaceX;

    Fixed startPosX;
    Fixed startPosY;

    int8_t jumpDirection;
    uint8_t actionDisabledFrames;
    uint8_t movementDisabledFrames;
    uint8_t steerDisabledFrames;

    uint8_t throwProtectionFrames;
    uint8_t strikeProtectionFrames;

    uint8_t parryHoldFreebieFrames;
    uint8_t parryFreeze;
    uint8_t tumbleFrames;

    uint8_t forcedPoseStatus;
    uint8_t actionStatus;
    uint8_t jumpStatus;

    int16_t landingAdjust;

    Fixed posOffsetX;
    Fixed posOffsetY;
    Fixed bgOffsetX;
    Fixed boneOffsetX;

    Fixed velocityX;
    Fixed velocityY;
    Fixed accelX;
    Fixed accelY;

    Fixed cancelVelocityX;
    Fixed cancelVelocityY;
    Fixed cancelAccelX;
    Fixed cancelAccelY;

    Fixed cancelInheritVelX;
    Fixed cancelInheritVelY;
    Fixed cancelInheritAccelX;
    Fixed cancelInheritAccelY;

    Fixed homeTargetX;
    Fixed homeTargetY;
    int homeTargetType;
    int homeTargetFrame;

    int ignoreSteerTypes;

    int health;
    int recoverableHealth;
    int recoverableHealthCooldown;
    int focus;
    int focusRegenCooldown;
    int deferredFocusCost;
    int gauge;

    int currentAction;
    int prevAction;
    int nextAction;
    int nextActionFrame;
    int actionInitialFrame;
    Fixed actionSpeed;
    Fixed currentFrameFrac;
    int currentFrame;
    int loopCount;
    int triggerInstantScale;
    int actionInstantScale;
    int triggerSuperGainScaling;
    int superLevel;

    // todo round begin action needs to set that
    int styleInstall;
    int styleInstallFrames;

    int airActionCounter;

    int currentInput;
    int currentInputOwnerSpace;
    // todo could keep track of frames since any input as a further optim
    uint16_t framesSinceLastInput;

    // hitting side
    __uint128_t canHitID;

    int prevHitStop;
    int hitStop;
    int pendingHitStop;
    int timeInHitStop;
    int hitSpanFrames;
    int warudoFrames;

    int scalingTriggerID;
    int lastParryFrame;
    uint32_t lastTriggerInput;
    Trigger *pLastTrigger;
    uint8_t chainComboMask;

    // getting hit side
    GuyRef pAttacker;
    int hitStun;
    hitBoxType lastHitType;
    uint16_t comboHitTypeMask;
    uint16_t hitIDsThisMove;
    uint16_t touchedIDsThisMove;
    int8_t throwRelease;

    Fixed hitVelX;
    Fixed hitAccelX;
    Fixed pushBackThisFrame;
    Fixed hitReflectVelX;
    Fixed hitReflectAccelX;
    Fixed reflectThisFrame;
    int16_t uniqueOpsAppliedMask;

    Fixed moveStartPos;

    // 2.0 was here
    int16_t currentScaling;
    int16_t pendingScaling;
    int16_t weirdThirdHitPendingScaling;
    int16_t superGainScaling;

    int16_t comboHits;
    int16_t juggleCounter;
    int comboDamage;
    int16_t lastDamageScale;
    int16_t lastScalingTriggerID;

    int16_t pendingUnlockHit;

    int16_t knockDownFrames;
    int16_t afterSlideKnockDownFrames;
    int16_t splatKnockDownFrames;
    int knockDownFrameCounter;

    Fixed groundBounceVelX;
    Fixed groundBounceVelY;
    Fixed groundBounceAccelX;
    Fixed groundBounceAccelY;

    Fixed groundSlideVelX;

    Fixed wallBounceVelX;
    Fixed wallBounceVelY;
    Fixed wallBounceAccelX;
    Fixed wallBounceAccelY;

    int16_t wallStopFrames;

    AtemiData *currentArmor;
    int16_t armorHitsLeft;

    int recoveryTiming;

    ActionRef forcedTrigger;

    float charColorR;
    float charColorG;
    float charColorB;

    int uniqueParam[uniqueParamCount];

    int uniqueTimerCount;

    int debuffTimer;

    Action *pCurrentAction;

    Simulation *pSim;

    struct defaultCopy
    {
        std::vector<GuyRef> minions;
        std::set<int> setDeferredTriggerIDs;
        std::set<ActionRef> frameTriggers;
        FixedBuffer<uint32_t, 150> inputBuffer; // todo how much is too much?
    } dc;

    // stuff that won't get copied around when dumping simulations
    struct noCopy
    {
        noCopy &operator =(__attribute__((unused)) const noCopy &rhs) { return *this; }

        int lastLogFrame = 0;
        std::deque<std::string> logQueue;
    } nc;

    friend void ResolveHits(Simulation *pSim, std::vector<PendingHit> &pendingHitList);
};

inline GuyRef& GuyRef::operator=(Guy* rhs) {
    pGuy = rhs;
    if (pGuy) {
        guyID = pGuy->getUniqueID();
    } else {
        guyID = -1;
    }
    return *this;
}

inline GuyRef::GuyRef(Guy *pGuy) {
    this->pGuy = pGuy;
    if (this->pGuy) {
        this->guyID = pGuy->getUniqueID();
    } else {
        this->guyID = -1;
    }
}
