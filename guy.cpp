#include <stdio.h>

#include <fstream>
#include <ios>
#include <vector>
#include <deque>
#include <chrono>
#include <thread>
#include <bitset>

#ifdef __EMSCRIPTEN__
#include <emscripten/html5.h>
#endif

#include "guy.hpp"
#include "main.hpp"
#include "render.hpp"
#include "ui.hpp"
#include <string>

#include <cmath>
#include <numbers>
#include <unordered_set>

#define log(channel, string) if (channel) { guyLog(channel, string); }
#define otherGuyLog(otherGuy, channel, string) if (channel) { otherGuy->guyLog(channel, string); }

bool doBoxesHitXAxis(Box box1, Box box2)
{
    if (box1.x + box1.w < box2.x) {
        return false;
    }
    if (box2.x + box2.w < box1.x) {
        return false;
    }
    return true;
}

bool doBoxesHitYAxis(Box box1, Box box2)
{
    if (box1.y + box1.h < box2.y) {
        return false;
    }
    if (box2.y + box2.h < box1.y) {
        return false;
    }
    return true;
}

bool doBoxesHit(Box box1, Box box2)
{
    if (!doBoxesHitXAxis(box1, box2)) {
        return false;
    }
    if (!doBoxesHitYAxis(box1, box2)) {
        return false;
    }
    //log ("boxes hit! " + std::to_string(box1.x.f() + box1.w.f() - box2.x.f()));
    return true;
}

bool matchFrameButton(int input, uint32_t okKeyFlags, uint32_t okCondFlags, uint32_t dcExcFlags = 0, uint32_t dcIncFlags = 0, uint32_t ngKeyFlags = 0, uint32_t ngCondFlags = 0, bool handleEdge = true)
{
    // do that before stripping held keys since apparently holding parry to drive rush depends on it
    if (dcExcFlags != 0 ) {
        if ((dcExcFlags & input) != dcExcFlags) {
            return false;
        }
    }
    if (dcIncFlags != 0 ) {
        if (!(dcIncFlags & input)) {
            return false;
        }
    }

    if (ngCondFlags & 2) {
        if ((input & 0xF) == (ngKeyFlags & 0xF)) {
            return false;
        }
    } else if (ngKeyFlags & input) {
        return false;
    }

    // commands can have only exc/inc flags?
    if (okKeyFlags == 0) {
        return true;
    }

    if (handleEdge) {
        input &= ~(LP+MP+HP+LK+MK+HK);
        input |= (input & (LP_pressed+MP_pressed+HP_pressed+LK_pressed+MK_pressed+HK_pressed)) >> 6;
        input &= ~(LP_pressed+MP_pressed+HP_pressed+LK_pressed+MK_pressed+HK_pressed);
    }

    if (okCondFlags & 2) {
        if ((input & 0xF) == (okKeyFlags & 0xF)) {
            return true; // match exact direction
        }
        return false;
    }

    if (okCondFlags & 1) {
        if (((input & 0xF) & (okKeyFlags & 0xF)) == (okKeyFlags & 0xF)) {
            return true; // match exact direction with slop
        }
        return false;
    }
    uint32_t match = okKeyFlags & input;

    if (okCondFlags & 0x80) {
        if (match == okKeyFlags) {
            return true; // match all?
        }
    } else if ((okCondFlags & 0x60) == 0x60) {
        if (std::bitset<32>(match).count() >= 2) {
            return true; // match 2?
        }
    } else {
        if (match != 0) {
            return true; // match any? :/
        }
    }


    return false;
}

void Guy::DoSteerKeyOperation(Fixed &value, Fixed keyValue, int operationType)
{
    switch (operationType) {
        case 4: // set sign.. ??
            if (value < Fixed(0)) {
                keyValue = -keyValue;
            }
            [[fallthrough]];
        case 1: // set
            value = keyValue;
            break;
        case 5: // add sign.. ??
            if (value < Fixed(0)) {
                keyValue = -keyValue;
            }
            [[fallthrough]];
        case 2: // add ?
            value = value + keyValue;
            break;
        case 3: // ratio
            value = value * keyValue;
            // we don't know for sure it's going to be negative at this point
            // but we won't know it's a ratio anymore by the time we know
            // odds are we're not gonna turn around with velocity probably
            // but it's still a bit of a hack
            if (direction < Fixed(0) && keyValue.data & 63) {
                value.data += 1;
            }
            break;
        default:
            log(logUnknowns, "Uknown steer keyoperation!");
            break;
    }
}

void Guy::guyLog(bool doLog, std::string logLine)
{
    if (!doLog) return;
    std::string frameDiff = to_string_leading_zeroes(pSim->frameCounter - nc.lastLogFrame, 3);
    std::string curFrame = to_string_leading_zeroes(currentFrame, 3);
    nc.logQueue.push_back(std::to_string(currentAction) + ":" + curFrame + "(+" + frameDiff + ") " + logLine);
    if (nc.logQueue.size() > 15) {
        nc.logQueue.pop_front();
    }
    nc.lastLogFrame = pSim->frameCounter;
}

bool Guy::conditionOperator(int op, int operand, int threshold, std::string desc)
{
    switch (op) {
        case 0:
            if (threshold == operand) return true;
            break;
        case 1:
            if (threshold != operand) return true;
            break;
        case 2:
            if (operand < threshold) return true;
            break;
        case 3:
            if (operand <= threshold) return true;
            break;
        case 4:
            if (operand > threshold) return true;
            break;
        case 5:
            if (operand >= threshold) return true;
            break;
        // supposedly AND - unused as of yet?
        // case 6:
        //     if  (operand & threshold) return true;
        //     break;
        default:
            log(logUnknowns, "unhandled " + desc + " operator");
            break;
    }
    return false;
}

Action* Guy::FindMove(int actionID, int styleID)
{
    ActionRef mapIndex(actionID, styleID);
    auto it = pCharData->actionsByID.find(mapIndex);

    if (it != pCharData->actionsByID.end()) {
        return it->second;
    }

    int parentStyleID = -1;
    if (styleID >= 0 && (size_t)styleID < pCharData->styles.size()) {
        parentStyleID = pCharData->styles[styleID].parentStyleID;
    }

    if (parentStyleID == -1) {
        return nullptr;
    }

    return FindMove(actionID, parentStyleID);
}

void Guy::Input(int input)
{
    currentInputOwnerSpace = input;
    int directionToUse = direction.i();
    if (directionToUse < 0) {
        currentInputOwnerSpace = invertDirection(currentInputOwnerSpace);
    }
    inputSideFlipped = needsTurnaround() && !inputIgnoresOpponentDirection;
    if (inputSideFlipped) {
        directionToUse *= -1;
    }
    if (directionToUse < 0) {
        input = invertDirection(input);
    }
    if (input == 0 && inputOverride != 0) {
        input = inputOverride;
    }

    if (warudo) {
        input |= FROZEN;
    }

    currentInput = input;

    framesSinceLastInput++;
    if (input != 0) {
        framesSinceLastInput = 0;
    }

    dc.inputBuffer.push_front(input);
}

std::string Guy::getActionName(int actionID)
{
    Action *pAction = FindMove(actionID, styleInstall);
    if (pAction) {
        return pAction->niceNameDyn;
    }
    return "invalid";
}

void Guy::UpdateActionData(void)
{
    if (opponentAction) {
        pCurrentAction = pOpponent->FindMove(currentAction, 0);
    } else {
        pCurrentAction = FindMove(currentAction, styleInstall);
    }

    if (pCurrentAction == nullptr) {
        log(logErrors, "couldn't find next action, reverting to 1 - style lapsed?");
        currentAction = 1;
        pCurrentAction = FindMove(currentAction, styleInstall);
    }

    if (pCurrentAction) {
        hasLooped = false;
        loopCount = pCurrentAction->loopCount;

        actionInstantScale = pCurrentAction->instantScale;
    }
}

bool Guy::RunFrame(bool advancingTime)
{
    dc.frameTriggers.clear();

    if (parryFreeze || (pOpponent && pOpponent->wallStopped && pOpponent->stunned)) {
        return false;
    }

    prevHitStop = getHitStop();

    if (!warudo && tokiWaUgokidasu) {
        tokiWaUgokidasu = false;
        if (!AdvanceFrame(advancingTime, false, true)) {
            delete this;
            return false;
        }
    }

    if (getWarudo()) {
        return false;
    }

    if (advancingTime && hitStop) {
        // specifically go through ignoreHitstop here
        timeInHitStop++;
    }

    if (advancingTime && getHitStop()) {
        hitStop--;
        if (getHitStop() == 0) {
            // increment the frame we skipped at the beginning of hitstop
            if (!AdvanceFrame(true, true, false)) {
                delete this;
                return false;
            }
        }
    }

    if (getHitStop()) {
        return false;
    }

    DoStatusKey(true);

    if (hitSpanFrames) {
        hitSpanFrames--;
    }

    // training mode refill rule, 'action' starts and both start regen (soon)
    // not in AdvanceFrame because that's where cooldown decreases and there's a sequencing issue if we do both there
    if (!pSim->match && advancingTime && didTrigger && currentAction != 17 && currentAction != 18 && focusRegenCooldown == -1 && !deferredFocusCost) {
        if (pOpponent && !pOpponent->comboHits) {
            focusRegenCooldown = 2;
            log(logResources, "regen cooldown " + std::to_string(focusRegenCooldown) + " (refill action start)");
            pOpponent->focusRegenCooldown = 2;
            otherGuyLog(pOpponent, logResources, "regen cooldown " + std::to_string(pOpponent->focusRegenCooldown) + " (refill action start)");
        }
    }

    if (advancingTime && uniqueTimer) {
        // might not be in the right spot, adjust if falling out of yoga float too early/late
        uniqueTimerCount++;
    }

    if (advancingTime && actionDisabledFrames) {
        actionDisabledFrames--;
    }
    if (advancingTime && movementDisabledFrames) {
        movementDisabledFrames--;
    }

    hitThisFrame = false;
    hitArmorThisFrame = false;
    hitAtemiThisFrame = false;
    hasBeenBlockedThisFrame = false;
    hasBeenParriedThisFrame = false;
    hasBeenPerfectParriedThisFrame = false;
    punishCounterThisFrame = false;
    grabbedThisFrame = false;
    normalGrabbedThisFrame = false;
    hitStunGrabbedThisFrame = false;
    beenHitThisFrame = false;
    grabAdjust = false;
    armorThisFrame = false;
    atemiThisFrame = false;
    nullifiedGrabThisFrame = false;
    landed = false;
    pushBackThisFrame = Fixed(0);
    reflectThisFrame = Fixed(0);
    offsetDoesNotPush = false;
    freeMovement = false;
    hurtBoxProxGuarded = false;
    positionProxGuarded = false;
    crossUpProtection = false;

    // set this before movement for this frame
    if (pOpponent && fixAbs(getPosX() - pOpponent->getPosX()) <= Fixed(10.0)) {
        crossUpProtection = true;
    }

    if (pCurrentAction != nullptr)
    {
        if (isProjectile && !projDataInitialized && pCurrentAction && pCurrentAction->pProjectileData) {
            ProjectileData *pProjData = pCurrentAction->pProjectileData;
                projHitCount = pProjData->hitCount;
                if (projHitCount == 0) {
                    // stuff that starts at hitcount 0 is probably meant to die some other way
                    // todo implement lifetime, ranges, etc
                    projHitCount = -1;
                }
                // log("initial hitcount " + std::to_string(projHitCount));

                hitSpanFrames = 0;
                airborne = pProjData->airborne;
                obeyHitID = (pProjData->flagsExt & (1<<0));
                limitShotCategory = pProjData->category;
                noPush = pProjData->noPush;
                projLifeTime = pProjData->lifeTime;

                if (projLifeTime <= 0) {
                    projLifeTime = 360;
                }

                projLifeTime--;

                projDataInitialized = true;
        } else {
            // todo there's a status bit for this?
            noPush = false; // might be overridden below
        }

        if (!pendingWarudo) {
            DoWorldKey();
        }

        DoLockKey();

        Fixed prevPosOffset = posOffsetX;

        Fixed prevPosY = getPosY();

        if (!noPlaceXNextFrame && !setPlaceX) {
            posOffsetX = Fixed(0);
        }

        if (!noPlaceYNextFrame && !setPlaceY) {
            posOffsetY = Fixed(0);
        }

        // assuming it doesn't stick for now
        ignoreSteerTypes = 0;

        // if we're already unlocked from opponent action, don't advance place
        if (!pOpponent || !pOpponent->pendingUnlockHitDelayed) {
            DoPlaceKey();
        }

        // landing by placekey is just no longer being airborne
        if (prevPosY > Fixed(0) && getPosY() - Fixed(landingAdjust) <= Fixed(0) && airborne) {
            airborne = false;
        }

        noPlaceXNextFrame = false;
        noPlaceYNextFrame = false;

        Fixed prevVelX = velocityX;

        cancelInheritVelX = Fixed(0);
        cancelInheritVelY = Fixed(0);
        cancelInheritAccelX = Fixed(0);
        cancelInheritAccelY = Fixed(0);

        DoSteerKey();

        prevVelX = velocityX;
        Fixed prevVelY = velocityY;

        if (!noAccelNextFrame) {
            if (!(ignoreSteerTypes & (1 << 3))) {
                velocityX = velocityX + accelX;
            }
            if (!(ignoreSteerTypes & (1 << 4))) {
                velocityY = velocityY + accelY;
            }
        } else {
            noAccelNextFrame = false;
        }

        if ((velocityY * prevVelY) < Fixed(0) || (accelY != Fixed(0) && velocityY == Fixed(0))) {
            startsFalling = true;
        } else {
            startsFalling = false;
        }

        // log(std::to_string(currentAction) + " " + std::to_string(prevVelX) + " " + std::to_string(velocityX));

        // ?? just projectiles that happen to be hovering can u turn from accel??
        if ((!isProjectile || getPosY() == Fixed(0)) && ((velocityX * prevVelX) < Fixed(0) || (accelX < Fixed(0) && (prevVelX*velocityX == Fixed(0))))) {
            // sign change?
            velocityX = Fixed(0);
            accelX = Fixed(0);
        }

        if (!steerDisabledFrames) {
            if (!(ignoreSteerTypes & (1 << 0))) {
                posX = posX + (velocityX * direction);
            }
            if (!(ignoreSteerTypes & (1 << 1))) {
                posY = posY + velocityY;
            }
        } else if (steerDisabledFrames) {
            steerDisabledFrames--;
        }

        if (pOpponent && !pOpponent->warudo) {
            if (hitVelX != Fixed(0)) {
                if (!locked && !nageKnockdown) {
                    posX = posX + hitVelX;
                }
                pushBackThisFrame = hitVelX;

                Fixed prevHitVelX = hitVelX;
                hitVelX = hitVelX + hitAccelX;
                if ((hitVelX * prevHitVelX) < Fixed(0) || (hitAccelX != Fixed(0)&& hitVelX == Fixed(0))) {
                    hitAccelX = Fixed(0);
                    hitVelX = Fixed(0);
                }
            }
        }

        if (!isProjectile) {
            // if done on movement, psycho mine becomes airborne when it starts tracking player and stops looping
            if (prevPosY == Fixed(0) && getPosY() > Fixed(0)) {
                airborne = true; // i think we should go by statusKey instead?
            }
        }

        counterState = false;
        punishCounterState = false;
        forceKnockDownState = false;
        throwTechable = false;
        canBlock = false;
        noWallJump = false;
        ignoreBodyPush = false;
        bodyPushIntangible = false;
        ignoreHitStop = false;
        ignoreScreenPush = false;
        ignoreCornerPushback = false;
        inputIgnoresOpponentDirection = false;
        getBehind = false;
        noAutoTurn = false;
        teleported = false;
        landingFlag = false;

        DoSwitchKey();
        DoEventKey(pCurrentAction, currentFrame, prevPosOffset);

        if (advancingTime && countingDownInstall && styleInstallFrames) {
            styleInstallFrames--;

            if ( styleInstallFrames < 0) {
                styleInstallFrames = 0;
                countingDownInstall = false;
            }

            if (styleInstallFrames == 0) {
                ExitStyle();
            }
        }

        if (pOpponent && pOpponent->pendingUnlockHit) {
            HitEntry *pEntry = &pOpponent->pCharData->hitByID[pOpponent->pendingUnlockHit]->common[0];
            if (pEntry->throwRelease == 1) {
                // pOpponent->posX = pOpponent->posX + (pOpponent->posOffsetX * pOpponent->direction);
                // pOpponent->posOffsetX = Fixed(0);
                // pOpponent->bgOffsetX = Fixed(0);
                ignorePlace = true;
            }
        }
    }

    return true;
}

void Guy::RunFramePostPush(void)
{
    if (!getWarudo()) {
        bool frozen = (pOpponent && pOpponent->getWarudo()) || superFreeze;
        bool holdPoison = poisoned && debuffTimer == 1 && hitStun > 0;
        if (poisoned && !frozen && !holdPoison) {
            if (health > 1) {
                health--;
            } else if (recoverableHealth > 0) {
                recoverableHealth--;
            }
            recoverableHealthCooldown = 120;
        }
        if (debuffTimer > 0 && !frozen && !holdPoison) {
            debuffTimer--;
            if (debuffTimer == 0) {
                poisoned = false;
            }
        }
        if (!poisoned) {
            // really, if bomb
            if (debuffTimer == 1 && prevHitStop == 1) {
                debuffTimer = 5;
            } else if (debuffTimer == 1 && prevHitStop > 0) {
                debuffTimer++;
            }
        }
    }

    if (parryFreeze || warudo || (pOpponent && pOpponent->wallStopped && pOpponent->stunned)) {
        return;
    }

    if (!wallStopped || !stunned) {
        DoFocusRegen();
    }

    DoStatusKey();

    // throw tech - do it before AdvanceFrame to prevent sequencing issue
    // todo modern
    if (locked && pOpponent && pOpponent->throwTechable && (currentInput & (LP+LK)) == LP+LK && nextAction == -1) {
        nextAction = 320;
        hitStop = 0;
        hitStun = 0;
        pOpponent->nextAction = 321;
        pOpponent->hitStop = 0;
        if (needsTurnaround()) {
            switchDirection();
        }
    }

    if (recoverableHealthCooldown && !superFreeze) {
        recoverableHealthCooldown--;
    }

    if (recoverableHealth && !recoverableHealthCooldown && (!pOpponent || !pOpponent->warudo)) {
        recoverableHealth -= 2;
        health += 2;
        if (recoverableHealth < 0) {
            health += recoverableHealth;
            recoverableHealth = 0;
        }
        if (health > pCharData->vitality) {
            health = pCharData->vitality;
        }
    }

    if (deferredFocusCost < 0 && (!pOpponent || !pOpponent->warudo)) {
        setFocus(focus + deferredFocusCost);
        log(logResources, "focus " + std::to_string(deferredFocusCost) + ", total " + std::to_string(focus));
        deferredFocusCost = 0;
        if (!parrying || !successfulParry) {
            if (!setFocusRegenCooldown(parrying?240:120)) {
                focusRegenCooldown--;
            }
            focusRegenCooldownFrozen = true;
        }
        log(logResources, "regen cooldown " + std::to_string(focusRegenCooldown) + " (deferred spend, frozen)");
    }

    if (getHitStop()) {
        return;
    }



    DoShotKey(pCurrentAction, currentFrame, true);

    if (touchedWall && pushBackThisFrame != Fixed(0) && pOpponent && pOpponent->reflectThisFrame == Fixed(0)) {
        pOpponent->deferredReflect = true;
        log (logTransitions, "deferred reflect!");
    }
}

bool Guy::ExecuteTrigger(Trigger *pTrigger)
{
    if (FindMove(pTrigger->actionID, styleInstall) == nullptr) {
        return false;
    }

    pLastTrigger = pTrigger;

    nextAction = pTrigger->actionID;
    uint64_t flags = pTrigger->flags;

    blocking = false;
    moveStartPos = getPosX();

    bool normalAttack = flags & (1ULL<<11);
    bool uniqueAttack = flags & (1ULL<<12);
    bool specialAttack = flags & (1ULL<<13) || flags & (1ULL<<14); // 14 is EX looks like
    bool superAttack = flags & (1ULL<<15);
    // one-way, reset on combo end
    if (pOpponent && pOpponent->getHitStun()) {
        driveRushCancel = driveRushCancel || flags & (1ULL<<20);
        parryDriveRush =  parryDriveRush || flags & (1ULL<<21);
    }
    bool dash = flags & (1ULL<<22) || flags & (1ULL<<23);
    bool jump = flags & (1ULL<<26);
    parrying = flags & (1ULL<<40);

    // if (flags & (1ULL<<20)) {
    //     if (setFocusRegenCooldown(120)) {
    //         focusRegenCooldown--;
    //     }
    // }
    if (flags & (1ULL<<21)) {
        if (setFocusRegenCooldown(240)) {
            focusRegenCooldown--;
        }
    }
    if (specialAttack || superAttack) {
        isDrive = false;
        wasDrive = false;
    }
    if (isDrive && (normalAttack || uniqueAttack)) {
        wasDrive = true;
    }
    if (!isDrive) {
        wasDrive = false;
    }

    if (parrying && getCrouching()) {
        nextAction = 489;
    }

    if (parrying) {
        successfulParry = false;
        subjectToParryRecovery = true;
    }

    if (jump) {
        jumped = true;

        if (flags & (1ULL<<46)) {
            jumpDirection = 1;
        } else if (flags & (1ULL<<47)) {
            jumpDirection = -1;
        } else {
            jumpDirection = 0;
        }

        log(logTransitions, "forced jump status from trigger, direction " + std::to_string(jumpDirection));
    }

    triggerInstantScale = pTrigger->comboInst;
    triggerSuperGainScaling = pTrigger->comboSuperScaling;

    superAction = flags & (1ULL<<15);
    superLevel = 0;
    if (flags & (1ULL<<7)) superLevel = 1;
    if (flags & (1ULL<<8)) superLevel = 2;
    if (flags & (1ULL<<9)) superLevel = 3;
    if (flags & (1ULL<<10)) superLevel = 3; // ca?

    if (flags & (1ULL<<43)) {
        int button = -1;
        if (flags & (1ULL<<4)) button = 0; // l
        if (flags & (1ULL<<5)) button = 1;
        if (flags & (1ULL<<6)) button = 2;
        if (button > -1 && flags & (1ULL<<1)) button += 3; // kicks
        if (button > -1) {
            chainComboMask |= 1<<button;
        }
    } else {
        chainComboMask = 0;
    }

    // meters
    if (pTrigger->needsFocus) {
        deferredFocusCost = pTrigger->focusCost;
        log(logResources, "queuing deferred cost");
        if (uniqueID == 0) {
            pSim->comboProbe.focusSpend += deferredFocusCost;
        }
    }
    if (focusRegenCooldownFrozen) {
        // if we cancel out of the od move
        focusRegenCooldownFrozen = false;
        // for some reason first-frame cancel of dash doesn't do that...
        if ((!jump && !dash) && focusRegenCooldown) {
            focusRegenCooldown--;
        }
        log(logResources, "regen cooldown unfrozen (cancelled out of freeze move)");
    }

    if (pTrigger->needsGauge) {
        if (!infiniteGauge) {
            gauge -= pTrigger->gaugeCost;
        }
        if (uniqueID == 0) {
            pSim->comboProbe.gaugeSpend += pTrigger->gaugeCost;
        }
        if (gauge < 0) {
            log(logErrors, "not eonugh gauge to execute?! not supposed to happen");
        }
    }

    if (styleInstall >= 0 && (size_t)styleInstall < pCharData->styles.size()) {
        StyleData &style = pCharData->styles[styleInstall];
        if ((normalAttack || uniqueAttack) && style.terminateState & (1<<29)) {
            RevokeStyle();
        }
        if (specialAttack && style.terminateState & (1<<30)) {
            RevokeStyle();
        }
        if (superAttack && style.terminateState & (1<<31)) {
            RevokeStyle();
        }
    }
    return true;
}

bool Guy::CheckTriggerGroupConditions(int conditionFlag, int stateFlag)
{
    bool conditionMet = false;
    if ( conditionFlag & (1<<0) && hitThisMove) {
        conditionMet = true;
    }
    if ( conditionFlag & (1<<1) && hasBeenBlockedThisMove) {
        conditionMet = true;
    }
    if ( conditionFlag & (1<<2) &&
        (!hitThisMove && !hasBeenBlockedThisMove &&
        !hitAtemiThisMove && !hitArmorThisMove &&
        !hasBeenParriedThisMove && !hasBeenPerfectParriedThisMove)) {
        conditionMet = true;
    }
    if ( conditionFlag & (1<<3) && hitArmorThisMove) {
        conditionMet = true;
    }
    if ( conditionFlag & (1<<10) && (hitCounterThisMove || hitPunishCounterThisMove)) {
        conditionMet = true;
    }
    if ( conditionFlag & (1<<11) && hitAtemiThisMove) {
        conditionMet = true;
    }
    if ( conditionFlag & (1<<12) && hasBeenParriedThisMove) {
        conditionMet = true;
    }
    if ( conditionFlag & (1<<13) && hasBeenPerfectParriedThisMove) {
        conditionMet = true;
    }

    if (!conditionMet) {
        return false;
    }

    bool checkingState = false;
    bool stateMatch = false;
    if (stateFlag & (1<<18)) {
        checkingState = true;
        if (jumped && jumpDirection == 0) {
            stateMatch = true;
        }
    }
    if (stateFlag & (1<<19)) {
        checkingState = true;
        if (jumped && jumpDirection == 1) {
            stateMatch = true;
        }
    }
    if (stateFlag & (1<<20)) {
        checkingState = true;
        if (jumped && jumpDirection == -1) {
            stateMatch = true;
        }
    }
    // if (!!(stateFlag & (1<<4)) == jumped) {
    //     stateMatch = true;
    // }

    if (checkingState && !stateMatch) {
        return false;
    }

    return true;
}

bool Guy::CheckTriggerConditions(Trigger *pTrigger, int fluffFramesBias)
{
    if (pSim->match && !pSim->timerStarted) {
        return false;
    }

    if (hitStun) {
        if (blocking) {
            // blockstun cancel
            if (!(pTrigger->flags & (1ULL<<39ULL))) {
                return false;
            }
        } else {
            return false;
        }
    }

    if ( pTrigger->validStyles != 0 && !(pTrigger->validStyles & (1 << styleInstall)) ) {
        return false;
    }

    if (!pTrigger->okKeyFlags && !pTrigger->dcExcFlags && !pTrigger->dcIncFlags) {
        // some triggers don't seem hooked to anything?
        return false;
    }

    if (pTrigger->flags & (1ULL<<43)) {
        int button = -1;
        if (pTrigger->flags & (1ULL<<4)) button = 0; // l
        if (pTrigger->flags & (1ULL<<5)) button = 1;
        if (pTrigger->flags & (1ULL<<6)) button = 2;
        if (button > -1 && pTrigger->flags & (1ULL<<1)) button += 3; // kicks
        if (button > -1 && chainComboMask & (1<<button)) {
            return false;
        }
    }

    if (pTrigger->useUniqueParam && pTrigger->condParamID >= 0 && pTrigger->condParamID < uniqueParamCount) {
        if (!conditionOperator(pTrigger->condParamOp, uniqueParam[pTrigger->condParamID], pTrigger->condParamValue, "trigger unique param")) {
            return false;
        }
    }

    if (pTrigger->limitShotCount > 0) {
        int count = 0;
        for ( auto minion : dc.minions ) {
            if (minion->limitShotCategory < 0) {
                continue;
            }
            if (pTrigger->limitShotCategory & (1 << minion->limitShotCategory)) {
                count++;
            }
        }
        if (count >= pTrigger->limitShotCount) {
            return false;
        }
    }

    if (pTrigger->airActionCountLimit > 0) {
        if (airActionCounter >= pTrigger->airActionCountLimit) {
            return false;
        }
    }

    if (pTrigger->vitalOp != 0) {
        float vitalRatio = (float)health / pCharData->vitality * 100;

        switch (pTrigger->vitalOp) {
            case 2:
                if (vitalRatio > pTrigger->vitalRatio) {
                    // todo figure out exact rounding rules here
                    return false;
                }
                break;
            default:
                log(logUnknowns, "unknown vital op on trigger " + std::to_string(pTrigger->id));
                return false;
                break;
        }
    }

    bool checkingRange = false;
    bool rangeCheckMatch = true;

    if (pTrigger->rangeCondition) {
        checkingRange = true;
    }

    switch (pTrigger->rangeCondition) {
        case 3:
        case 4:
        case 5:
            if (getPosY() < pTrigger->rangeParam) {
                rangeCheckMatch = false;
            }
            if (pTrigger->rangeCondition == 4 && !(velocityY > Fixed(0))) {
                // rnage check on the way up? waive if not going up
                rangeCheckMatch = true;
            }
            if (pTrigger->rangeCondition == 5 && !(velocityY < Fixed(0) || landed)) {
                // rnage check on the way down? waive if not going down
                rangeCheckMatch = true;
            }
            break;
        default:
            log(logUnknowns, "unimplemented range cond " + std::to_string(pTrigger->rangeCondition));
            break;
        case 0:
            break;
    }

    if (checkingRange && !rangeCheckMatch) {
        return false;
    }

    if (pTrigger->stateCondition && !(pTrigger->stateCondition & (1 << (getPoseStatus() - 1)))) {
        return false;
    }

    // meters
    if (pTrigger->needsFocus) {
        if (focus == 0 || burnout) {
            // no need to check cost here as we can bottom out this bar
            return false;
        }
    }

    if (pTrigger->needsGauge && !infiniteGauge) {
        if (gauge < pTrigger->gaugeCost) {
            return false;
        }
    }

    // prevent non-jump triggers if about to jump
    bool a,b,c;
    // only before frame advance
    if (fluffFramesBias == 1 && canMove(a,b,c, fluffFramesBias) && (currentInput & 1)) {
        if (!(pTrigger->flags & (1ULL<<26))) {
            return false;
        }
    }

    return true;
}

bool Guy::MatchNormalCommandInput(CommandInput *pInput, uint32_t &inputBufferCursor, uint32_t maxSearch, bool needPositiveEdge) {
    bool pass = false;
    bool fail = false;
    bool match = false;
    uint32_t inputOkKeyFlags = pInput->okKeyFlags;
    uint32_t inputOkCondFlags = pInput->okCondFlags;
    int lastMatchInput = -1;

    bool matchThisFrame = false;
    while (inputBufferCursor < maxSearch)
    {
        int bufferInput = dc.inputBuffer[inputBufferCursor];

        bool inputNg = false;
        bool inputFail = false;

        // we venture past the allowed buffer here technically
        bool onlyNegativeEdge = needPositiveEdge && inputBufferCursor == maxSearch - 1;

        if (pInput->ngCondFlags & 2) {
            if ((bufferInput & 0xF) == (pInput->ngKeyFlags & 0xF)) {
                inputNg = true;
            }
        } else if (pInput->ngKeyFlags & bufferInput) {
            inputNg = true;
        }
        if (pInput->failCondFlags & 2 && pInput->failKeyFlags != 0) {
            if ((bufferInput & 0xF) == (pInput->failKeyFlags & 0xF)) {
                inputFail = true;
            }
        } else if (pInput->failKeyFlags & bufferInput) {
            inputFail = true;
        }
        if (inputFail && !match) {
            fail = true;
            break;
        }
        if (!inputNg && matchFrameButton(bufferInput, inputOkKeyFlags, inputOkCondFlags)) {
            if (onlyNegativeEdge) {
                break;
            }
            match = true;
            matchThisFrame = true;
            lastMatchInput = inputBufferCursor;
            if (inputOkCondFlags & 1) {
                // inclusive lever shift initial match
                // turn the match into exclusive of current lever position to look for the edge of it settling here
                inputOkCondFlags &= ~1;
                inputOkCondFlags |= 2;
                inputOkKeyFlags = bufferInput & 0xF;
            }
        } else if (match) {
            matchThisFrame = false;
            break;
        }
        if (onlyNegativeEdge) {
            break;
        }
        // if (pCommand->id == 36) {
        //     guyLog(logErrors, std::to_string(inputID) + " " + std::to_string(inputOkKeyFlags) +
        //     " inputbuffercursor " + std::to_string(inputBufferCursor) + " matchThisInput " + std::to_string(matchThisFrame) + " buffer " + std::to_string(bufferInput));
        // }
        inputBufferCursor++;
    }

    // if (fail) {
    //     if (pCommand->id == 36) {
    //         guyLog(logErrors, "fail " + std::to_string(dc.inputBuffer[inputBufferCursor]));
    //     }
    //     break;
    // }

    pass = false;
    if (!fail && match) {
        pass = true;
        if (matchThisFrame && needPositiveEdge) {
            // need positive edge but never not-matched until end of window
            pass = false;
        }
    }

    // in strings of inclusive lever matches the last pass might pass the next one too, so don't
    if (pass && lastMatchInput != -1) {
        inputBufferCursor = lastMatchInput + 1;
    }

    return pass;
}

bool Guy::MatchChargeCommandInput(Charge *pCharge, uint32_t &cursorPos, uint32_t maxSearch) {
    bool pass = false;
    uint32_t inputOkKeyFlags = pCharge->okKeyFlags;
    uint32_t inputOkCondFlags = pCharge->okCondFlags;
    uint32_t chargeFrames = pCharge->chargeFrames;
    uint32_t dirCount = 0;
    while (cursorPos < dc.inputBuffer.size() && cursorPos < maxSearch)
    {
        if (matchFrameButton(dc.inputBuffer[cursorPos], inputOkKeyFlags, inputOkCondFlags)) {
            dirCount++;
            if (dirCount >= chargeFrames) {
                break;
            }
        }
        else {
            dirCount = 0;
        }
        cursorPos++;
    }

    if (dirCount >= chargeFrames) {
        pass = true;
    }

    return pass;
}

bool Guy::MatchRotateCommandInput(CommandInput *pCommandInput, uint32_t &cursorPos, uint32_t searchArea) {
    // two schemes in parallel?
    int pointsGotten = 0;
    int rotateNeededMask = 0;

    int pointsGottenDiag = 0;
    int diagNeededMask = 0;

    uint32_t cursorPosCopy = cursorPos;
    while (cursorPosCopy < dc.inputBuffer.size() && cursorPosCopy < searchArea)
    {
        int bufferInput = dc.inputBuffer[cursorPosCopy];

        // first scheme, 426 + any up
        if (bufferInput == Input::BACK && (rotateNeededMask & BACK) == 0) {
            rotateNeededMask |= Input::BACK;
            pointsGotten++;
        }
        if (bufferInput == Input::DOWN && (rotateNeededMask & DOWN) == 0) {
            rotateNeededMask |= Input::DOWN;
            pointsGotten++;
        }
        if (bufferInput == Input::FORWARD && (rotateNeededMask & FORWARD) == 0) {
            rotateNeededMask |= Input::FORWARD;
            pointsGotten++;
        }
        if (bufferInput & Input::UP && (rotateNeededMask & UP) == 0) {
            rotateNeededMask |= Input::UP;
            pointsGotten++;
        }

        // second scheme, diagonals
        if (bufferInput == (BACK|UP) && (diagNeededMask & UP) == 0) {
            diagNeededMask |= Input::UP;
            pointsGottenDiag++;
        }
        if (bufferInput == (UP|FORWARD) && (diagNeededMask & FORWARD) == 0) {
            diagNeededMask |= Input::FORWARD;
            pointsGottenDiag++;
        }
        if (bufferInput == (FORWARD|DOWN) && (diagNeededMask & DOWN) == 0) {
            diagNeededMask |= Input::DOWN;
            pointsGottenDiag++;
        }
        if (bufferInput == (DOWN|BACK) && (diagNeededMask & BACK) == 0) {
            diagNeededMask |= Input::BACK;
            pointsGottenDiag++;
        }

        if (pointsGotten == pCommandInput->rotatePointsNeeded || pointsGottenDiag == pCommandInput->rotatePointsNeeded) {
            return true;
        }

        if (rotateNeededMask == (UP|DOWN|BACK|FORWARD) || diagNeededMask == (UP|DOWN|BACK|FORWARD)) {
            // allow both schemes to mix and match for 720s
            rotateNeededMask = 0;
            diagNeededMask = 0;
            int maxPointsGotten = std::max(pointsGotten, pointsGottenDiag);
            pointsGotten = maxPointsGotten;
            pointsGottenDiag = maxPointsGotten;
        }

        cursorPosCopy++;
    }
    return false;
}

bool Guy::MatchCommandInput(CommandInput *pCommandInput, uint32_t &cursorPos, uint32_t startSearch, uint32_t maxSearch, bool needPositiveEdge) {
    bool pass = false;
    if (pCommandInput->type == InputType::Rotation) {
        while (cursorPos < maxSearch - 1) {
            if (MatchRotateCommandInput(pCommandInput, cursorPos, cursorPos + pCommandInput->numFrames)) {
                pass = true;
                break;
            }
            cursorPos++;
        }
    } else if (pCommandInput->type == InputType::ChargeRelease) {
        if (pCommandInput->pCharge) {
            pass = MatchChargeCommandInput(pCommandInput->pCharge, cursorPos, maxSearch);
        }
    } else {
        uint32_t inputSearchArea = startSearch + pCommandInput->numFrames;
        if (needPositiveEdge) {
            inputSearchArea += 1; // one grace frame to look for the negative edge
        }
        // todo or is this fine?
        if (pCommandInput->numFrames == -1) {
            inputSearchArea = maxSearch;
        }
        if (inputSearchArea > dc.inputBuffer.size()) {
            inputSearchArea = dc.inputBuffer.size();
        }
        if (inputSearchArea > maxSearch) {
            inputSearchArea = maxSearch;
        }
        pass = MatchNormalCommandInput(pCommandInput, cursorPos, inputSearchArea, needPositiveEdge);
    }
    return pass;
}

bool Guy::MatchCommand(CommandVariant *pVariant, int startInput, uint32_t startCursorPos, uint32_t initialI, uint32_t timedInput)
{
    int maxSearch = startCursorPos + pVariant->totalMaxFrames + 1;
    uint32_t inputBufferCursor = startCursorPos;

    if (startInput == -1) {
        // all done!
        return true;
    }

    CommandInput &input = pVariant->inputs[startInput];
    if (input.type == InputType::ChargeRelease && input.pCharge) {
        if (timedInput == (uint32_t)-1) {
            // no input with its own timing
            maxSearch = initialI + input.pCharge->chargeFrames + input.pCharge->keepFrames;
        } else {
            // see notes with 1/19/26 spab/gel discussion
            // charge until first timed input + extra 1f per untimed input
            int untimedInputs = 0;
            while (pVariant->inputs[untimedInputs + 1].numFrames == -1) {
                untimedInputs++;
            }
            uint32_t keepLimit = timedInput + input.pCharge->chargeFrames + input.pCharge->keepFrames + untimedInputs;
            uint32_t commandLimit = initialI + input.pCharge->chargeFrames + pVariant->totalMaxFrames - 1 + untimedInputs;
            maxSearch = std::min(keepLimit, commandLimit);
        }
    }

    bool needPositiveEdge = startInput != 0;
    bool pass = false;
    do {
        // recursive depth first search to try all combinations
        // todo make simple walk forward an option for less lenient matching
        pass = MatchCommandInput(&input, inputBufferCursor, startCursorPos, maxSearch, needPositiveEdge);

        if (!pass) {
            return false;
        }

        uint32_t nextTimedInput = timedInput;
        if (startInput != 0 && input.type == InputType::Normal && input.numFrames != -1) {
            nextTimedInput = inputBufferCursor;
        }
        if (MatchCommand(pVariant, startInput - 1, inputBufferCursor, initialI, nextTimedInput)) {
            return true;
        }
    } while (pass);

    return false;
}

bool Guy::MatchInitialInput(Trigger *pTrigger, uint32_t &cursorPos, bool forDefer)
{
    uint32_t okKeyFlags = pTrigger->okKeyFlags;
    uint32_t okCondFlags = pTrigger->okCondFlags;
    uint32_t ngKeyFlags = pTrigger->ngKeyFlags;
    uint32_t dcExcFlags = pTrigger->dcExcFlags;
    uint32_t dcIncFlags = pTrigger->dcIncFlags;
    int precedingTime = forDefer ? 0 : pTrigger->precedingTime;
    bool match = false;
    uint32_t initialCursorPos = cursorPos;
    int initialI = -1;
    bool initialMatch = false;
    // current frame + buffer
    int hitStopTime = timeInHitStop;
    uint32_t initialSearch = 1 + precedingTime + hitStopTime;
    if (dc.inputBuffer.size() < (size_t)initialSearch) {
        initialSearch = dc.inputBuffer.size();
    }
    // early out if no input
    if (framesSinceLastInput > initialSearch) {
        return false;
    }
    if (!dc.inputBuffer.size()) {
        return false;
    }

    bool doParallelSearch = false;
    int parallelButtonsNeeded = -1;
    if ((okCondFlags & 0x60) == 0x60) {
        doParallelSearch = true;
        parallelButtonsNeeded = 2;
    }
    if (okCondFlags & 0x80) {
        doParallelSearch = true;
        parallelButtonsNeeded = std::bitset<32>(okKeyFlags & (LP+MP+HP+LK+MK+HK)).count();
        if (parallelButtonsNeeded < 2) {
            doParallelSearch = false;
        }
    }
    if (doParallelSearch) {
        int parallelMatchesFound = 0;
        int button = LP;
        bool allButtonsPressed = false;
        bool atLeastOneNotConsumed = true; // todo disable this for now - is it a flag?
        initialSearch += 1; // one frame of slop to find plink buttons
        if (dc.inputBuffer.size() < (size_t)initialSearch) {
            initialSearch = dc.inputBuffer.size();
        }
        while (button <= HK) {
            if (button & okKeyFlags) {
                cursorPos = initialCursorPos;
                initialMatch = false;
                while (cursorPos < initialSearch) {
                    if (matchFrameButton(dc.inputBuffer[cursorPos], button, 0, dcExcFlags, dcIncFlags, ngKeyFlags))
                    {
                        if (!(dc.inputBuffer[cursorPos] & CONSUMED)) {
                            atLeastOneNotConsumed = true;
                        }
                        if ((int)std::bitset<32>(dc.inputBuffer[cursorPos] & okKeyFlags).count() >= parallelButtonsNeeded) {
                            // the buttons must be in the not-slopped search window
                            if (initialSearch - cursorPos > 1) {
                                allButtonsPressed = true;
                            }
                        }
                        initialMatch = true;
                    } else if (initialMatch == true) {
                        cursorPos--;
                        // set most recent initialI to get marked consumed?
                        if (initialI == -1 || (int)cursorPos < initialI) {
                            initialI = cursorPos;
                        }
                        break; // break once initialMatch no longer true, set i on last true
                    }
                    cursorPos++;
                }
                if (initialMatch) {
                    parallelMatchesFound++;
                }
            }
            button = button << 1;
        }
        initialMatch = atLeastOneNotConsumed && allButtonsPressed && (parallelMatchesFound >= parallelButtonsNeeded);
    } else {
        bool atLeastOneNotConsumed = false;
        while (cursorPos < initialSearch)
        {
            // possible to be all zeroes?
            if ((okKeyFlags || dcExcFlags || dcIncFlags) && matchFrameButton(dc.inputBuffer[cursorPos], okKeyFlags, okCondFlags, dcExcFlags, dcIncFlags, ngKeyFlags))
            {
                if (!(dc.inputBuffer[cursorPos] & CONSUMED)) {
                    atLeastOneNotConsumed = true;
                }
                initialMatch = true;
                initialI = cursorPos;
                match = true;
                if (okCondFlags & 1 && okCondFlags & 1024) {
                    // inclusive lever shift initial match
                    // turn the match into exclusive of current lever position to look for the edge of it settling here
                    okCondFlags &= ~1;
                    okCondFlags |= 2;
                    okKeyFlags = dc.inputBuffer[cursorPos] & 0xF;
                }
            } else if (initialMatch == true) {
                cursorPos--;
                initialI = cursorPos;
                match = false;
                break; // break once initialMatch no longer true, set i on last true
            }
            if ((dc.inputBuffer[cursorPos] & FROZEN) && (cursorPos == (initialSearch - 1)) && initialSearch < dc.inputBuffer.size()) {
                // only search for 16 frames into freeze, or for held buttons for longer
                bool heldSincePress = (okKeyFlags & (LP+MP+HP+LK+MK+HK)) && matchFrameButton(dc.inputBuffer[cursorPos], okKeyFlags, okCondFlags, 0, 0, ngKeyFlags, 0, false);
                if (initialSearch < 15 || (heldSincePress && pSim->lastFreezeType != 1)) {
                    initialSearch++;
                }
            }
            // if (pTrigger->id == 6) {
            //     log(logTriggers, "natch " + std::to_string(match) + " " + std::to_string(cursorPos));
            // }
            cursorPos++;
        }
        if (match && cursorPos < dc.inputBuffer.size() && !((okKeyFlags || dcExcFlags || dcIncFlags) && matchFrameButton(dc.inputBuffer[cursorPos], okKeyFlags, okCondFlags, dcExcFlags, dcIncFlags, ngKeyFlags))) {
            match = false;
        }
        if (atLeastOneNotConsumed == false) {
            // if (pTrigger->id == 6) {
            //     log(logTriggers, "kill 1");
            // }
            initialMatch = false;
        }
        if (okCondFlags & 1024 && match) {
            // if we never got to not-matching, we never saw the initial edge
            initialMatch = false;
        }
    }
    if (initialI == -1) {
        initialI = cursorPos;
    }
    if (dc.inputBuffer.size() && (size_t)initialI >= dc.inputBuffer.size()) {
        initialI = dc.inputBuffer.size() - 1;
    }
    cursorPos = initialI;
    // for held inputs if we didn't find a valid positive edge, make sure we're still held
    if (okKeyFlags == 0 && (match || (dc.inputBuffer[initialI] & CONSUMED))) {
        if (dcExcFlags != 0 ) {
            if ((dcExcFlags & currentInput) != dcExcFlags) {
                return false;
            }
        }
        if (dcIncFlags != 0 ) {
            if (!(dcIncFlags & currentInput)) {
                return false;
            }
        }
        // only positive edge for held inputs during defer in.. hitstun... yep
        if (forDefer && hitStun) {
            return false;
        }
    } else {
        if (initialMatch && pTrigger->flags & (1ULL<<40)) {
            lastParryFrame = pSim->frameCounter - initialI;
            //log(logTriggers, "lastParryFrame " + std::to_string(lastParryFrame));
        }
    }
    return initialMatch;
}

bool Guy::CheckTriggerCommand(Trigger *pTrigger, uint32_t &initialI, bool forDefer)
{
    initialI = 0;
    while (true) {
        bool initialMatch = MatchInitialInput(pTrigger, initialI, forDefer);
        if (!initialMatch) {
            return false;
        }

        if ( pTrigger->pCommandClassic == nullptr ) {
            // simple single-input command, initial match is enough
            return true;
        } else {
            Command *pCommand = pTrigger->pCommandClassic;

            for (auto& variant : pCommand->variants) {
                if (MatchCommand(&variant, variant.inputs.size() - 1, initialI, initialI)) {
                    return true;
                }
            }
        }

        // command did not pass with initial match, continue walking for another potential initial match in the window
        initialI++;
    }

    return false;
}

const int triggerCheckArraySize = 1024;

struct TriggerCheckState {
    int triggerID;
    int actionID;
    Trigger *pTrigger;
    bool hasNormal;
    bool hasDeferred;
    bool hasAntiNormal;
    bool late;
};

void Guy::DoTriggers(int fluffFrameBias)
{
    if (hitStop && ignoreHitStop) {
        return;
    }

    std::set<int> keptDeferredTriggerIDs;
    bool hasTriggerKey = pCurrentAction && !pCurrentAction->triggerKeys.empty();
    if (hasTriggerKey || fluffFrames(fluffFrameBias))
    {
        TriggerCheckState triggers[triggerCheckArraySize];
        int triggerCount = 0;

        if (hasTriggerKey) {
            for (auto& triggerKey : pCurrentAction->triggerKeys)
            {
                if (triggerKey.startFrame > currentFrame || triggerKey.endFrame <= currentFrame) {
                    continue;
                }

                if (triggerKey.validStyle != 0 && !(triggerKey.validStyle & (1 << styleInstall))) {
                    continue;
                }

                // todo modern
                if (!triggerKey.normalControls) {
                    continue;
                }

                bool defer = triggerKey.other & 1<<6;
                int condition = triggerKey.condition;
                int state = triggerKey.state;

                bool antiNormal = triggerKey.other & 1<<17;

                if (!defer && !CheckTriggerGroupConditions(condition, state)) {
                    continue;
                }

                if (!triggerKey.pTriggerGroup) {
                    continue;
                }

                TriggerGroup *pTriggerGroup = triggerKey.pTriggerGroup;
                for (auto& entry : pTriggerGroup->entries)
                {
                    int actionID = entry.actionID;
                    int triggerID = entry.triggerID;
                    int entryIndex = -1;
                    for (int i = 0; i < triggerCount; i++) {
                        if (triggers[i].triggerID == triggerID) {
                            entryIndex = i;
                            break;
                        }
                    }

                    if (entryIndex == -1) {
                        if (triggerCount >= triggerCheckArraySize) {
                            log(logErrors, "trigger check array overflow!!");
                            continue;
                        }
                        entryIndex = triggerCount++;
                        triggers[entryIndex].triggerID = triggerID;
                        triggers[entryIndex].actionID = actionID;
                        triggers[entryIndex].pTrigger = entry.pTrigger;
                        triggers[entryIndex].hasNormal = false;
                        triggers[entryIndex].hasDeferred = false;
                        triggers[entryIndex].hasAntiNormal = false;
                        triggers[entryIndex].late = false;
                    }

                    if (!defer && !antiNormal) {
                        triggers[entryIndex].hasNormal = true;
                        triggers[entryIndex].late = currentFrame != triggerKey.startFrame && !canAct() && !airborne;

                        if (pTriggerGroup->id == 0 && (!pSim->match || pSim->timerStarted)) {
                            freeMovement = true;
                        }
                    }
                    if (defer && !antiNormal) {
                        triggers[entryIndex].hasDeferred = true;
                    }
                    if (antiNormal) {
                        triggers[entryIndex].hasAntiNormal = true;
                    }
                }
            }
        }

        // add trigger group 0 in fluff frames and prox guard
        bool addTriggerGroupZero = fluffFrames(fluffFrameBias);
        if (proxGuard()) {
            addTriggerGroupZero = true;
        }

        if (addTriggerGroupZero) {
            chainComboMask = 0;
            if (!pSim->match || pSim->timerStarted) {
                freeMovement = true;
            }

            auto it = pCharData->triggerGroupByID.find(0);
            if (it != pCharData->triggerGroupByID.end()) {
                TriggerGroup *pTriggerGroup = it->second;
                for (auto& entry : pTriggerGroup->entries) {
                    int actionID = entry.actionID;
                    int triggerID = entry.triggerID;
                    int entryIndex = -1;
                    for (int i = 0; i < triggerCount; i++) {
                        if (triggers[i].triggerID == triggerID) {
                            entryIndex = i;
                            break;
                        }
                    }

                    if (entryIndex == -1) {
                        if (triggerCount >= triggerCheckArraySize) {
                            log(logErrors, "trigger check array overflow!!");
                            continue;
                        }
                        entryIndex = triggerCount++;
                        triggers[entryIndex].triggerID = triggerID;
                        triggers[entryIndex].actionID = actionID;
                        triggers[entryIndex].pTrigger = entry.pTrigger;
                        triggers[entryIndex].hasNormal = true;
                        triggers[entryIndex].hasDeferred = false;
                        triggers[entryIndex].hasAntiNormal = false;
                        triggers[entryIndex].late = false;
                    }

                    triggers[entryIndex].hasNormal = true;
                }
            }
        }

        // possibly need a fixed array here too if it shows up in mining profile
        std::set<uint32_t> initialIsToConsume;

        std::sort(triggers, triggers + triggerCount, [](const TriggerCheckState& a, const TriggerCheckState& b) {
            return a.triggerID < b.triggerID;
        });

        // walk in reverse sorted trigger ID order
        for (int idx = triggerCount - 1; idx >= 0; idx--)
        {
            TriggerCheckState& trigState = triggers[idx];
            int triggerID = trigState.triggerID;
            int actionID = trigState.actionID;
            Trigger *pTrigger = trigState.pTrigger;

            if (!pTrigger) {
                continue;
            }

            bool forceTrigger = false;

            if (forcedTrigger == ActionRef(actionID, styleInstall)) {
                forceTrigger = true;
            }

            bool recordThisTrigger = true;

            if (!recordFrameTriggers) {
                recordThisTrigger = false;
            } else if (!recordLateCancels && trigState.late) {
                recordThisTrigger = false;
            }

            if (recordThisTrigger && trigState.hasNormal && CheckTriggerConditions(pTrigger, fluffFrameBias)) {
                dc.frameTriggers.insert(ActionRef(actionID, styleInstall));
            }

            uint32_t initialI = 0;

            if (dc.setDeferredTriggerIDs.find(triggerID) != dc.setDeferredTriggerIDs.end()) {
                // check deferred trigger activation
                if (trigState.hasNormal && CheckTriggerConditions(pTrigger, fluffFrameBias)) {
                    log(logTriggers, "did deferred trigger " + std::to_string(actionID));

                    if (ExecuteTrigger(pTrigger)) {
                        // skip further triggers and cancel any delayed triggers
                        dc.setDeferredTriggerIDs.clear();
                        keptDeferredTriggerIDs.clear();
                        break;
                    }
                }

                // carry forward
                if (trigState.hasDeferred) {
                    keptDeferredTriggerIDs.insert(triggerID);
                }

                // skip further triggers
                if (trigState.hasAntiNormal) {
                    break;
                }
            } else if (forceTrigger || CheckTriggerCommand(pTrigger, initialI, !trigState.hasNormal)) {
                log(logTriggers, "trigger " + std::to_string(actionID) + " " + std::to_string(triggerID) + " defer " +
                    std::to_string(trigState.hasDeferred) + " normal " + std::to_string(trigState.hasNormal) +
                    + " antinormal " + std::to_string(trigState.hasAntiNormal) + "initialI " + std::to_string(initialI));
                if (trigState.hasDeferred || trigState.hasAntiNormal) {
                    // queue the deferred trigger
                    dc.setDeferredTriggerIDs.insert(triggerID);
                    keptDeferredTriggerIDs.insert(triggerID);

                    if (!trigState.hasAntiNormal) {
                        initialIsToConsume.insert(initialI);
                    }

                    if (trigState.hasAntiNormal) {
                        break;
                    }
                }

                if (trigState.hasNormal && !trigState.hasAntiNormal && CheckTriggerConditions(pTrigger, fluffFrameBias)) {
                    if (ExecuteTrigger(pTrigger)) {
                        // consume the input by removing matching edge bits from matched initial input
                        // otherwise chains trigger off of one input since the cancel window starts
                        // before input buffer ends
                        //int okKeyFlags = (*pTrigger)["norm"]["ok_key_flags"];
                        //dc.inputBuffer[initialI] &= ~((okKeyFlags & (LP+MP+HP+LK+MK+HK)) << 6);

                        dc.inputBuffer[initialI] |= CONSUMED;
                        lastTriggerInput = dc.inputBuffer[initialI];

                        // skip further triggers and cancel any delayed triggers
                        dc.setDeferredTriggerIDs.clear();
                        keptDeferredTriggerIDs.clear();
                        break;
                    }
                }
            }
        }

        for (auto &initialI : initialIsToConsume) {
            dc.inputBuffer[initialI] |= CONSUMED;
            // if someone uses both trigger input branch and multiple ambiguous deferred triggers,
            // we have to start remembering trigger input per kept deferred trigger
            lastTriggerInput = dc.inputBuffer[initialI];
        }
    }

    for (int id : dc.setDeferredTriggerIDs) {
        if (keptDeferredTriggerIDs.find(id) == keptDeferredTriggerIDs.end()) {
            log(logTriggers, "forgetting deferred trigger " + std::to_string(id));
        }
    }
    dc.setDeferredTriggerIDs = keptDeferredTriggerIDs;
}

Box Guy::rectToBox(Rect *pRect, Fixed offsetX, Fixed offsetY, int dir)
{
    Box outBox;
    outBox.x = Fixed(pRect->xOrig * dir - pRect->xRadius) + offsetX;
    outBox.y = Fixed(pRect->yOrig - pRect->yRadius) + offsetY;
    outBox.w = Fixed(pRect->xRadius * 2);
    outBox.h = Fixed(pRect->yRadius * 2);
    return outBox;
}

void Guy::getPushBoxes(std::vector<Box> *pOutPushBoxes, std::vector<RenderBox> *pOutRenderBoxes)
{
    if (!pCurrentAction) {
        return;
    }

    for (auto& pushBoxKey : pCurrentAction->pushBoxKeys)
    {
        if (pushBoxKey.startFrame > currentFrame || pushBoxKey.endFrame <= currentFrame) {
            continue;
        }

        if (!CheckHitBoxCondition(pushBoxKey.condition)) {
            continue;
        }

        Fixed rootOffsetX = pushBoxKey.offsetX;
        Fixed rootOffsetY = pushBoxKey.offsetY;
        rootOffsetX = posX + ((rootOffsetX + posOffsetX) * direction);
        rootOffsetY = rootOffsetY + posY + posOffsetY;

        Box rect = rectToBox(pushBoxKey.rect, rootOffsetX, rootOffsetY, direction.i());
        if (pOutPushBoxes) {
            pOutPushBoxes->push_back(rect);
        }
        if (pOutRenderBoxes) {
            pOutRenderBoxes->push_back({rect, 30.0, {0.4,0.35,0.0}});
        }
    }
}

void Guy::getHurtBoxes(std::vector<HurtBox> *pOutHurtBoxes, std::vector<HurtBox> *pOutThrowBoxes, std::vector<RenderBox> *pOutRenderBoxes)
{
    if (!pCurrentAction) {
        return;
    }

    bool drive = isDrive || wasDrive;
    bool parry = currentAction >= 480 && currentAction <= 489;
    // doesn't work for all chars, prolly need to find a system bit like drive
    bool di = currentAction >= 850 && currentAction <= 859;

    for (auto& hurtBoxKey : pCurrentAction->hurtBoxKeys)
    {
        if (hurtBoxKey.startFrame > currentFrame || hurtBoxKey.endFrame <= currentFrame) {
            continue;
        }

        if (!CheckHitBoxCondition(hurtBoxKey.condition)) {
            continue;
        }

        bool isArmor = hurtBoxKey.isArmor;
        bool isAtemi = hurtBoxKey.isAtemi;
        int immune = hurtBoxKey.immunity;
        int typeFlags = hurtBoxKey.flags;

        Fixed rootOffsetX = hurtBoxKey.offsetX;
        Fixed rootOffsetY = hurtBoxKey.offsetY;
        rootOffsetX = posX + ((rootOffsetX + posOffsetX) * direction);
        rootOffsetY = rootOffsetY + posY + posOffsetY;

        HurtBox baseBox;
        if (isArmor) {
            baseBox.flags |= armor;
            baseBox.pAtemiData = hurtBoxKey.pAtemiData;
        }
        if (isAtemi) {
            baseBox.flags |= atemi;
        }
        // reverse hitbox type, which ones they interact with
        if (!(typeFlags & 1)) {
            baseBox.flags |= invul_hit;
        }
        if (!(typeFlags & 2)) {
            baseBox.flags |= invul_projectile;
        }
        if (immune & (1<<0)) {
            baseBox.flags |= invul_standing_opponent;
        }
        if (immune & (1<<1)) {
            baseBox.flags |= invul_crouching_opponent;
        }
        if (immune & (1<<2)) {
            baseBox.flags |= invul_airborne_opponent;
        }

        for (auto pRect : hurtBoxKey.legRects) {
            HurtBox newBox = baseBox;
            newBox.box = rectToBox(pRect, rootOffsetX, rootOffsetY, direction.i());
            newBox.flags |= legs;
            if (pOutHurtBoxes) {
                if (newBox.flags & (armor | atemi)) {
                    pOutHurtBoxes->insert(pOutHurtBoxes->begin(), newBox);
                } else {
                    pOutHurtBoxes->insert(pOutHurtBoxes->end(), newBox);
                }
            }
            if (pOutRenderBoxes) {
                if (newBox.flags & armor) {
                    pOutRenderBoxes->insert(pOutRenderBoxes->begin(), {newBox.box, 30.0, {0.8,0.5,0.0}, drive,parry,di});
                } else {
                    pOutRenderBoxes->insert(pOutRenderBoxes->begin(), {newBox.box, 25.0f, {charColorR,charColorG,charColorB}, drive,parry,di});
                }
            }
        }
        for (auto pRect : hurtBoxKey.bodyRects) {
            HurtBox newBox = baseBox;
            newBox.box = rectToBox(pRect, rootOffsetX, rootOffsetY, direction.i());
            newBox.flags |= body;
            if (pOutHurtBoxes) {
                if (newBox.flags & (armor | atemi)) {
                    pOutHurtBoxes->insert(pOutHurtBoxes->begin(), newBox);
                } else {
                    pOutHurtBoxes->insert(pOutHurtBoxes->end(), newBox);
                }
            }
            if (pOutRenderBoxes) {
                if (newBox.flags & armor) {
                    pOutRenderBoxes->insert(pOutRenderBoxes->begin(), {newBox.box, 30.0, {0.8,0.5,0.0}, drive,parry,di});
                } else {
                    pOutRenderBoxes->insert(pOutRenderBoxes->begin(), {newBox.box, 25.0f, {charColorR,charColorG,charColorB}, drive,parry,di});
                }
            }
        }
        for (auto pRect : hurtBoxKey.headRects) {
            HurtBox newBox = baseBox;
            newBox.box = rectToBox(pRect, rootOffsetX, rootOffsetY, direction.i());
            newBox.flags |= head;
            if (pOutHurtBoxes) {
                if (newBox.flags & (armor | atemi)) {
                    pOutHurtBoxes->insert(pOutHurtBoxes->begin(), newBox);
                } else {
                    pOutHurtBoxes->insert(pOutHurtBoxes->end(), newBox);
                }
            }
            if (pOutRenderBoxes) {
                if (newBox.flags & armor) {
                    pOutRenderBoxes->insert(pOutRenderBoxes->begin(), {newBox.box, 30.0, {0.8,0.5,0.0}, drive,parry,di});
                } else {
                    pOutRenderBoxes->insert(pOutRenderBoxes->begin(), {newBox.box, 17.5f, {charColorR,charColorG,charColorB}, drive,parry,di});
                }
            }
        }

        for (auto pRect : hurtBoxKey.throwRects) {
            HurtBox newBox = baseBox;
            newBox.box = rectToBox(pRect, rootOffsetX, rootOffsetY, direction.i());
            if (pOutThrowBoxes) {
                pOutThrowBoxes->push_back(newBox);
            }
            if (pOutRenderBoxes) {
                pOutRenderBoxes->push_back({newBox.box, 35.0, {0.15,0.20,0.8}, drive,parry,di});
            }
        }
    }
}

void Guy::getHitBoxes(std::vector<HitBox> *pOutHitBoxes, std::vector<RenderBox> *pOutRenderBoxes, hitBoxType typeFilter, hitBoxType typeExclude)
{
    if (!pCurrentAction) {
        return;
    }

    bool drive = isDrive || wasDrive;

    for (auto& hitBoxKey : pCurrentAction->hitBoxKeys)
    {
        if (typeFilter != none && hitBoxKey.type != typeFilter) {
            continue;
        }
        if (typeExclude != none && hitBoxKey.type == typeExclude) {
            continue;
        }
        if (hitBoxKey.startFrame > currentFrame || hitBoxKey.endFrame <= currentFrame) {
            continue;
        }

        if (!CheckHitBoxCondition(hitBoxKey.condition)) {
            continue;
        }

        if (hitBoxKey.hasValidStyle && !(hitBoxKey.validStyle & (1 << styleInstall))) {
            continue;
        }

        Fixed rootOffsetX = hitBoxKey.offsetX;
        Fixed rootOffsetY = hitBoxKey.offsetY;
        rootOffsetX = posX + ((rootOffsetX + posOffsetX) * direction);
        rootOffsetY = rootOffsetY + posY + posOffsetY;

        hitBoxType type = hitBoxKey.type;
        color collisionColor = {1.0,0.0,0.0};
        if (type == domain) {
            collisionColor = {1.0,0.0,0.0};
        } else if (type == destroy_projectile) {
            collisionColor = {0.0,1.0,0.5};
        } else if (type == proximity_guard) {
            collisionColor = {0.5,0.5,0.5};
        } else if (type == screen_freeze) {
            collisionColor = {0.0,0.4,0.9};
        } else if (type == clash) {
            collisionColor = {0.0,0.7,0.2};
        }

        float thickness = 50.0;
        if (type == proximity_guard) {
            thickness = 5.0;
        }

        if (type == domain) {
            Box rect = {-4096,-4096,8192,8192};
            if (pOutRenderBoxes) {
                pOutRenderBoxes->push_back({rect, thickness, collisionColor, drive});
            }
            if (pOutHitBoxes) {
                pOutHitBoxes->push_back({rect, type, hitBoxKey.hitID, hitBoxKey.flags, hitBoxKey.pHitData, hitBoxKey.pAtemiData});
            }
        } else {
            for (auto pRect : hitBoxKey.rects) {
                Fixed rootOffsetToUse = rootOffsetX;
                if (hitBoxKey.flags & fixed_position) {
                    rootOffsetToUse = moveStartPos + hitBoxKey.offsetX * direction;
                }
                Box rect = rectToBox(pRect, rootOffsetToUse, rootOffsetY, direction.i());
                if (pOutRenderBoxes) {
                    pOutRenderBoxes->push_back({rect, thickness, collisionColor, drive && type != proximity_guard});
                }

                if (pOutHitBoxes) {
                    pOutHitBoxes->push_back({rect, type, hitBoxKey.hitID, hitBoxKey.flags, hitBoxKey.pHitData, hitBoxKey.pAtemiData});
                }
            }
        }
    }
}

void Guy::getUniqueBoxes(std::vector<UniqueBox> *pOutHitBoxes, std::vector<RenderBox> *pOutRenderBoxes)
{
    if (!pCurrentAction) {
        return;
    }

    for (auto& hitBoxKey : pCurrentAction->uniqueBoxKeys)
    {
        if (hitBoxKey.startFrame > currentFrame || hitBoxKey.endFrame <= currentFrame) {
            continue;
        }

        if (!CheckHitBoxCondition(hitBoxKey.condition)) {
            continue;
        }

        Fixed rootOffsetX = hitBoxKey.offsetX;
        Fixed rootOffsetY = hitBoxKey.offsetY;
        rootOffsetX = posX + ((rootOffsetX + posOffsetX) * direction);
        rootOffsetY = rootOffsetY + posY + posOffsetY;

        color boxColor = hitBoxKey.uniquePitcher ? color(0.3,0.496,0.5) : color(0.422,0.265,0.429);

        for (auto pRect : hitBoxKey.rects) {
            Box rect = rectToBox(pRect, rootOffsetX, rootOffsetY, direction.i());
            if (pOutRenderBoxes) {
                pOutRenderBoxes->push_back({rect, 50.0, boxColor, false});
            }
            if (pOutHitBoxes) {
                pOutHitBoxes->push_back({rect, hitBoxKey.checkMask, hitBoxKey.uniquePitcher, hitBoxKey.applyOpToTarget, &hitBoxKey.ops});
            }
        }
    }
}


void Guy::Render(float a /* = 1.0f */, bool showDomain) {
    Fixed fixedX = posX + (posOffsetX * direction);
    Fixed fixedY = posY + posOffsetY;
    float x = fixedX.f();
    float y = fixedY.f();

    std::vector<RenderBox> renderBoxes;
    getHurtBoxes(nullptr, nullptr, &renderBoxes);
    getPushBoxes(nullptr, &renderBoxes);
    getHitBoxes(nullptr, &renderBoxes, hitBoxType::none, showDomain ? hitBoxType::none : hitBoxType::domain);
    getUniqueBoxes(nullptr, &renderBoxes);

    for (auto box : renderBoxes) {
        drawHitBox(box.box,thickboxes?box.thickness:1,0.0,box.col,box.drive,box.parry,box.di,a);
    }

    if (renderPositionAnchors && a == 1.0f) {
        float radius = 6.0;
        float thickness = thickboxes?radius:1;
        drawBox(x-radius/2,y-radius/2,radius,radius,thickness,0.0,charColorR,charColorG,charColorB,1.0);
        // radius = 5.0;
        // drawBox(x-radius/2,y-radius/2,radius,radius,thickness,1.0,1.0,1.0,0.2);

        // meters
        if (!isProjectile) {
            drawBox(x - 35.0, y - 1.0, focus / float(maxFocus) * 30.0, 3.0, 1.0, 0.0, !burnout ? 0.20 : 0.7, !burnout ? 0.80 : 0.7, !burnout ? 0.0 : 0.7, 1.0);
            drawBox(x + 5.0, y - 1.0, gauge / float(pCharData->gauge) * 30.0, 3.0, 1.0, 0.0, 0.0, 0.80, 0.80, 1.0);
            drawBox(x - 35.0, y + 5.0, health / float(pCharData->vitality) * 70.0, 3.0, 1.0, 0.0, 0.9, health > 2500 ? 0.90 : 0.0, health > 2500 ? 0.90 : 0.0, 1.0);
        }
    }
}

int Guy::getFrameMeterColorIndex() {
    int ret = 0;
    if (punishCounterState) {
        ret = 2;
    }
    if (counterState) {
        ret = 3;
    }
    std::vector<HitBox> hitBoxes;
    getHitBoxes(&hitBoxes);
    for (auto &hitBox : hitBoxes) {
        if (hitBox.type != proximity_guard && hitBox.type != screen_freeze) {
            ret = 4;
        }
    }
    bool a,b,c;
    if (canMove(a,b,c)) {
        ret = 1;
    }
    if (hitStun) {
        ret = 5;
    }
    if (getHitStop() || warudo) {
        ret = 6;
    }
    if (pOpponent && pOpponent->wallStopped && pOpponent->stunned) {
        ret = 6;
    }
    if (parryFreeze || superFreeze) {
        ret = 6;
    }
    return ret;
}

bool Guy::Push(Guy *pOtherGuy)
{
    if ( !pOtherGuy ) return false;

    // might need to put this at the end if we find ordering difference, but convenient for now
    for (GuyRef minion : pOtherGuy->getMinions()) {
        Push(minion);
    }

    // seems like ignore hitstop bit lingers for one frame but just for push?
    // probably symptom of an ordering difference
    bool canPush = !(warudo || (getHitStop() && !wasIgnoreHitStop));
    bool otherGuyCanPush = !(pOtherGuy->warudo || (pOtherGuy->getHitStop() && !pOtherGuy->wasIgnoreHitStop));
    if (!canPush && !otherGuyCanPush) return false;

    if (didPush || pOtherGuy->didPush) return false;
    // for now, maybe there's other rules
    if (isProjectile && !pOtherGuy->isProjectile) return false;
    if (!isProjectile && pOtherGuy->isProjectile) return false;
    if (bodyPushIntangible || pOtherGuy->bodyPushIntangible) return false;

    // do reflect before push, since vel could be winning to push us flush against someone
    // in theory should do before wall touch too but not sure if both can be touching the
    // wall at the same time while stll being affected by reflect
    DoReflect();
    pOtherGuy->DoReflect();

    if (isProjectile) {
        if (projHitCount <= 0 || pOtherGuy->projHitCount <= 0) {
            return false;
        }
        // if (getHitStop() && pOtherGuy->getHitStop()) {
        //     return false;
        // }
    }

    std::vector<Box> pushBoxes;
    std::vector<Box> otherPushBoxes;
    getPushBoxes(&pushBoxes);
    pOtherGuy->getPushBoxes(&otherPushBoxes);

    bool hasPushed = false;
    touchedOpponent = false;
    Fixed pushXLeft = 0;
    Fixed pushXRight = 0;
    for (auto pushbox : pushBoxes ) {
        for (auto otherPushBox : otherPushBoxes ) {
            if (doBoxesHit(pushbox, otherPushBox)) {
                // check hitcount in case we already clashed but still in hitstop
                if (isProjectile && pCurrentAction->pProjectileData && projHitCount > 0 &&
                    pOtherGuy->isProjectile && pOtherGuy->pCurrentAction->pProjectileData && pOtherGuy->projHitCount > 0) {
                    // projectile clash
                    std::vector<HitBox> ownHitBoxes;
                    std::vector<HitBox> otherHitBoxes;
                    getHitBoxes(&ownHitBoxes, nullptr, none, proximity_guard);
                    pOtherGuy->getHitBoxes(&otherHitBoxes, nullptr, none, proximity_guard);

                    int ownHitStop = 0;
                    int otherHitStop = 0;

                    if (ownHitBoxes.size()) {
                        ownHitStop = ownHitBoxes.front().pHitData->common[0].hitStopOwner;
                    }
                    if (otherHitBoxes.size()) {
                        otherHitStop = otherHitBoxes.front().pHitData->common[0].hitStopOwner;
                    }
                    int clashHitStop = std::max(ownHitStop, otherHitStop);
                    // todo what if both? even frame?
                    if (pCurrentAction->pProjectileData->hitStopOverride > -1) {
                        clashHitStop = pCurrentAction->pProjectileData->hitStopOverride;
                    }
                    if (pOtherGuy->pCurrentAction->pProjectileData->hitStopOverride > -1) {
                        clashHitStop = pOtherGuy->pCurrentAction->pProjectileData->hitStopOverride;
                    }
                    if (pCurrentAction->pProjectileData->clashPriority < pOtherGuy->pCurrentAction->pProjectileData->clashPriority) {
                        projHitCount--;
                    } else if (pCurrentAction->pProjectileData->clashPriority > pOtherGuy->pCurrentAction->pProjectileData->clashPriority) {
                        pOtherGuy->projHitCount--;
                    } else {
                        projHitCount--;
                        pOtherGuy->projHitCount--;
                    }
                    if (clashHitStop) {
                        if (pCurrentAction->pProjectileData->hitStopToParent && pParent) {
                            pParent->addHitStop(clashHitStop+1);
                        }
                        addHitStop(clashHitStop+1);
                        if (pOtherGuy->pCurrentAction->pProjectileData->hitStopToParent && pOtherGuy->pParent) {
                            pOtherGuy->pParent->addHitStop(clashHitStop+1);
                        }
                        pOtherGuy->addHitStop(clashHitStop+1);
                    }

                    hitSpanFrames = pCurrentAction->pProjectileData->hitSpan;
                    steerDisabledFrames = pCurrentAction->pProjectileData->hitDisableMovementFrames;

                    pOtherGuy->hitSpanFrames = pOtherGuy->pCurrentAction->pProjectileData->hitSpan;
                    pOtherGuy->steerDisabledFrames = pOtherGuy->pCurrentAction->pProjectileData->hitDisableMovementFrames;
                }
                pushXLeft = fixMax(pushXLeft, pushbox.x + pushbox.w - otherPushBox.x);
                pushXRight = fixMin(pushXRight, pushbox.x - (otherPushBox.x + otherPushBox.w));
                //log(logTransitions, "push left/right " + std::to_string(pushXLeft.f()) + " " + std::to_string(pushXRight.f()));
                hasPushed = true;
                if (noPush) {
                    hasPushed = false;
                }
            }
        }
    }

    if ( hasPushed ) {
        //log(logTransitions, "pushXLeft " + std::to_string(pushXLeft.f()) + "pushXRight " + std::to_string(pushXRight.f()));
        // pushXLeft = fixMax(Fixed(0), pushXLeft);
        // pushXRight = fixMin(Fixed(0), pushXRight);

        // todo if you move fast enough to completely move through someone without ever touching them
        // it still needs to push apparently and there's no side-switch in that situation

        Fixed pushNeeded = Fixed(0);
        if (getAirborne() || pOpponent->getAirborne()) {
            if (teleported) {
                if (getPosX() < pOpponent->getPosX()) {
                    pushNeeded = -pushXLeft;
                }
                if (getPosX() > pOpponent->getPosX()) {
                    pushNeeded = -pushXRight;
                }
            } else {
                // if your pushbox descends on someone else's the same frame you land behind,
                // it seems to stay in front, hence using the last frame's position
                if (getLastPosX() < pOpponent->getLastPosX()) {
                    pushNeeded = -pushXLeft;
                }
                if (getLastPosX() > pOpponent->getLastPosX()) {
                    pushNeeded = -pushXRight;
                }
            }

            if (getPosX() == pOpponent->getPosX() && direction > Fixed(0)) {
                pushNeeded = -pushXLeft;
            }
            if (getPosX() == pOpponent->getPosX() && direction < Fixed(0)) {
                pushNeeded = -pushXRight;
            }
        } else {
            if (fixAbs(pushXLeft) < fixAbs(pushXRight)) {
                pushNeeded = -pushXLeft;
            } else if (fixAbs(pushXLeft) > fixAbs(pushXRight)) {
                pushNeeded = -pushXRight;
            } else {
                Fixed directionToUse = direction;
                if (getBehind) {
                    directionToUse = -directionToUse;
                } else if (pOpponent->getBehind) {
                    directionToUse = pOpponent->direction;
                }
                if (directionToUse > Fixed(0)) {
                    pushNeeded = -pushXLeft;
                } else {
                    pushNeeded = -pushXRight;
                }
            }
        }

        // if (fixAbs(pushXLeft) < fixAbs(pushXRight)) {
        //     pushNeeded = -pushXLeft;
        // }
        // if (onLeftWall() && !pOpponent->onLeftWall()) {
        //     pushNeeded = -pushXLeft;
        // }
        // if (!onLeftWall() && pOpponent->onLeftWall()) {
        //     pushNeeded = -pushXRight;
        // }
        // if (onRightWall() && !pOpponent->onRightWall()) {
        //     pushNeeded = -pushXRight;
        // }
        // if (!onRightWall() && pOpponent->onRightWall()) {
        //     pushNeeded = -pushXLeft;
        // }
        Fixed velDiff = velocityX * direction + pOtherGuy->velocityX * pOtherGuy->direction;
        log(logTransitions, "push needed " + std::to_string(pushNeeded.f()) +
" vel diff " + std::to_string(velDiff.f()) + " offset no push " + std::to_string
(offsetDoesNotPush));
        // if (velDiff * pushNeeded < 0.0) {
        //     // if velDiff different sign, we can deduct it
        //     if (fabsf(velDiff) > fabsf(pushNeeded)) {
        //         float velDiffSign = velDiff / fabsf(velDiff);
        //         velDiff = fabsf(pushNeeded) * velDiffSign;
        //     }
        //     if (velocityX > pOtherGuy->velocityX) {
        //         pOtherGuy->posX += velDiff;
        //     } else {
        //         posX += velDiff;
        //     }
        //     pushNeeded += velDiff;
        // }
        // log(logTransitions, "push still needed " + std::to_string(pushNeeded));


        if (pushNeeded != Fixed(0)) {

            // we only handle this one direction for now - let the other push witht hat logic
            // if both have it, we currently do order-dependent handling, need to check what
            // happens in reality (two simultaneous dashes, with and without gap)
            // todo figure out if this ever existed, or is this was just cosmetic offset
            // if (!offsetDoesNotPush && pOpponent->offsetDoesNotPush) {
            //     return false;
            // }

            // // does no-push-offset go against push? (different sign)
            // if (offsetDoesNotPush && posOffsetX * pushNeeded < Fixed(0)) {
            //      Fixed absOffset = fixAbs(posOffsetX);
            //     Fixed absPushNeeded = fixAbs(pushNeeded);

            //     if (absPushNeeded > absOffset) {
            //         posOffsetX = Fixed(0);
            //         absPushNeeded -= absOffset;
            //         // restore sign
            //         pushNeeded = absPushNeeded * (pushNeeded / fixAbs(pushNeeded));
            //     } else {
            //         pushNeeded = Fixed(0);
            //         absOffset -= absPushNeeded;
            //         // restore sign
            //         posOffsetX = absOffset * (posOffsetX / fixAbs(posOffsetX));
            //     }
            //     posX += pushNeeded;
            // }

            Fixed halfPushNeeded = pushNeeded / Fixed(2);

            // do regular push with any remaining pushNeeded
            bool winsPush = ignoreBodyPush || getBehind;
            bool otherWinsPush = pOtherGuy->ignoreBodyPush || pOtherGuy->getBehind;
            if ((winsPush && !otherWinsPush) || (warudo)) {
                pOtherGuy->posX -= pushNeeded;
            } else if ((!winsPush && otherWinsPush) || (pOtherGuy->warudo)) {
                posX += pushNeeded;
            } else {
                posX = posX + halfPushNeeded;
                pOtherGuy->posX = pOtherGuy->posX - halfPushNeeded;

                int fixedRemainder = pushNeeded.data - halfPushNeeded.data * 2;
                int frameNumber = pSim->frameCounter;

                //log(logTransitions, "fixedRemainder " + std::to_string(fixedRemainder) + " frameNum " +  std::to_string(frameNumber) + " " + getCharacter());

                // give remainder to either player depending on frame count
                if (frameNumber & 1) {
                    pOtherGuy->posX.data -= fixedRemainder;
                } else {
                    pOtherGuy->posX.data += fixedRemainder;
                }

                // if (frameNumber & 1) {
                //     posX.data += fixedRemainder;
                // } else {
                //     posX.data -= fixedRemainder;
                // }
            }

            // both are in contact now, slide back/forth appropriately if anyone got pushed into a wall
            Fixed wallDiff = Fixed(0);
            if (getPosX() < -wallDistance) {
                wallDiff = -wallDistance;
                wallDiff -= getPosX();
                touchedWall = true;
            }
            if (getPosX() > wallDistance) {
                wallDiff = wallDistance;
                wallDiff -= getPosX();
                touchedWall = true;
            }
            if (pOtherGuy->getPosX() < -wallDistance) {
                wallDiff = -wallDistance;
                wallDiff -= pOtherGuy->getPosX();
                pOtherGuy->touchedWall = true;
            }
            if (pOtherGuy->getPosX() > wallDistance) {
                wallDiff = wallDistance;
                wallDiff -= pOtherGuy->getPosX();
                pOtherGuy->touchedWall = true;
            }
            if (wallDiff != Fixed(0)) {
                posX += wallDiff;
                pOtherGuy->posX += wallDiff;
            }
        }

        // if we're pushing someone in hitstop, nobody else is gonna update that
        if (getHitStop()) {
            lastPosX = getPosX();
        }
        if (pOtherGuy->getHitStop()) {
            pOtherGuy->lastPosX = pOtherGuy->getPosX();
        }

        didPush = true;
        pOtherGuy->didPush = true;

        touchedOpponent = true; // could be touching anyone really but can fix later
        pOtherGuy->touchedOpponent = true;
        return true;
    }

    return false;
}

bool Guy::WorldPhysics(bool onlyFloor, bool projBoundaries, bool allowLanding)
{
    bool hasPushed = false;
    Fixed pushX = Fixed(0);
    bool floorpush = false;
    touchedWall = false;
    onLeftScreenWall = false;
    onRightScreenWall = false;
    didPush = false;
    bool projGoesThroughFloor = isProjectile && pCurrentAction->pProjectileData && pCurrentAction->pProjectileData->flags & (1<<14);

    if (!noPush) {
        // Floor

        Fixed landThreshold = Fixed(1);
        if (landingAdjust) {
            landThreshold = Fixed(0);
        }

        if (getPosY() - Fixed(landingAdjust) <= landThreshold) {
            //log("floorpush pos");
            floorpush = true;
        }

        if (projGoesThroughFloor && floorpush) {
            floorpush = false;
        }

        // walls and screen
        if (!onlyFloor) {
            Fixed screenCenterX = Fixed(0);
            if (pOpponent) {
                Guy *pScreenGuyOne = pOpponent;
                Guy *pScreenGuyTwo = isProjectile ? pParent.pGuy : this;
                Fixed bothPlayerPos = pScreenGuyOne->getLastPosX(true) + pScreenGuyTwo->getLastPosX(true);
                screenCenterX = bothPlayerPos / Fixed(2);
                int fixedRemainder = bothPlayerPos.data - screenCenterX.data * 2;
                screenCenterX.data += fixedRemainder;
                //log(logErrors, "screencenter " + std::to_string(screenCenterX.f()));
                screenCenterX = fixMax(-maxScreenCenterDisplacement, screenCenterX);
                screenCenterX = fixMin(maxScreenCenterDisplacement, screenCenterX);
                if (pScreenGuyOne->onLeftWall() || pScreenGuyTwo->onLeftWall()) {
                    screenCenterX = -maxScreenCenterDisplacement;
                }
                if (pScreenGuyOne->onRightWall() || pScreenGuyTwo->onRightWall()) {
                    screenCenterX = maxScreenCenterDisplacement;
                }
            }

            Fixed xForScreen = getPosX(true);
            Fixed x = getPosX();
            if (!isProjectile) {
                bool useBoneOffset = boneOffsetActive && !ignoreCornerPushback && !pendingUnlockHit && pOpponent && pOpponent->locked;
                bool attackerUsesBoneOffset = locked && pAttacker && pAttacker->boneOffsetActive && !pAttacker->ignoreCornerPushback && !pAttacker->pendingUnlockHit;
                // screen
                if (pOpponent && !ignoreScreenPush && !attackerUsesBoneOffset) {
                    if (screenCenterX != -maxScreenCenterDisplacement && xForScreen <= screenCenterX - maxPlayerDistance) {
                        pushX = -(xForScreen - (screenCenterX - maxPlayerDistance));
                        onLeftScreenWall = true;
                    }
                    if (screenCenterX != maxScreenCenterDisplacement && xForScreen >= screenCenterX + maxPlayerDistance) {
                        pushX = -(xForScreen - (screenCenterX + maxPlayerDistance));
                        onRightScreenWall = true;
                    }
                    if (pushX != Fixed(0)) {
                        log (logTransitions, "screen push " + std::to_string(pushX.f()));
                    }
                }

                if (useBoneOffset && fixAbs(x + boneOffsetX * direction) > fixAbs(x)) {
                    x += boneOffsetX * direction;
                }
                Fixed wall = getBehind ? wallDistance + Fixed(2) : wallDistance;
                if (x < -wall && !attackerUsesBoneOffset && !ignoreScreenPush) {
                    pushX = -(x - -wall);
                }
                if (x > wall && !attackerUsesBoneOffset && !ignoreScreenPush) {
                    pushX = -(x - wall);
                }
                bool bgPosStoppedByWall = pCharData->charVersion < 30;
                if (bgPosStoppedByWall && !cosmeticPlaceActive && !useBoneOffset && !attackerUsesBoneOffset && !ignoreScreenPush) {
                    if (xForScreen < -wallDistance && -(xForScreen - -wallDistance) > pushX) {
                        pushX = -(xForScreen - -wallDistance);
                    }
                    if (xForScreen > wallDistance && -(xForScreen - wallDistance) < pushX) {
                        pushX = -(xForScreen - wallDistance);
                    }
                }
            } else if (pCurrentAction->pProjectileData && pOpponent && (!projGoesThroughFloor || projBoundaries)) {
                Fixed &forward = pCurrentAction->pProjectileData->wallBoxForward;
                Fixed &back = pCurrentAction->pProjectileData->wallBoxBack;
                if (direction > Fixed(0)) {
                    if (forward != Fixed(0) || projBoundaries) {
                        Fixed nose = x + forward;
                        if (nose > projWallDistance) {
                            pushX = -(nose - projWallDistance);
                        }
                        if (projBoundaries && nose > screenCenterX + maxProjectileDistance) {
                            pushX = -(nose - (screenCenterX + maxProjectileDistance));
                        }
                    }
                    if (back != Fixed(0) || projBoundaries) {
                        Fixed tail = x - back;
                        if (tail < -projWallDistance) {
                            pushX = -(tail - -projWallDistance);
                        }
                        if (projBoundaries && tail < screenCenterX - maxProjectileDistance) {
                            pushX = -(tail - (screenCenterX - maxProjectileDistance));
                        }
                    }
                } else {
                    if (forward != Fixed(0) || projBoundaries) {
                        Fixed nose = x - forward;
                        if (nose < -projWallDistance) {
                            pushX = -(nose - -projWallDistance);
                        }
                        if (projBoundaries && nose < screenCenterX - maxProjectileDistance) {
                            pushX = -(nose - (screenCenterX - maxProjectileDistance));
                        }
                    }
                    if (back != Fixed(0) || projBoundaries) {
                        Fixed tail = x + back;
                        if (tail > projWallDistance) {
                            pushX = -(tail - projWallDistance);
                        }
                        if (projBoundaries && tail > screenCenterX + maxProjectileDistance) {
                            pushX = -(tail - (screenCenterX + maxProjectileDistance));
                        }
                    }
                }
            }
        }
    }

    if (pushX != Fixed(0)) {
        touchedWall = true;
        hasPushed = true;
    }

    if ((onLeftScreenWall || onRightScreenWall) && (parrying || pCharData->charVersion >= 25)) {
        // differentiate screen and wall for the purpose of reflect / stopping hitvel
        touchedWall = false;
        screenSplat = true; // still trigger splats/bounces
    }

    if (isProjectile && onWall(true)) {
        touchedWall = true;
    }

    if (isProjectile && !projBoundaries) {
        // projectiles never actually get pushed by the wall, they just want touchedWall for branches
        pushX = Fixed(0);
        hasPushed = false;
    }
    // you can still be in floor contact on your way up
    // especially with the 1 threshold
    bool landedByFloorPush = allowLanding && airborne && floorpush && velocityY < 0;

    if (forceLanding || landedByFloorPush)
    {
        velocityY = Fixed(0);
        accelY = Fixed(0);

        airborne = false;

        // we dont go through the landing transition here
        // we just need to go to the ground and not be airborne
        // so we can move after this script ends, like tatsu
        if (!forceLanding || knockDown) {
            landed = true;
        }
        if (!forceLanding) {
            bool doEmptyLanding = currentAction == 36 || currentAction == 37 || currentAction == 38 || currentAction == 48;
            if (hitStun && !locked && !knockDown) {
                // air recovery
                doEmptyLanding = true;
            }
            if (doEmptyLanding) {
                // empty jump landing, immediate transition
                // this is why empty jumps have a frame shaved off
                if (hitStun) {
                    nextAction = 39;
                    // air recovery landing
                    hitStun = 1;
                    strikeProtectionFrames = 1;
                    resetComboCount = true;
                } else {
                    nextAction = currentAction + 3;
                    if (currentAction == 48) {
                        nextAction = 40;
                    }
                }
                AdvanceFrame(false);
            }
        }
        log (logTransitions, "landed " + std::to_string(hitStun));
    }

    if (landed && locked && throwRelease == 3 && pOpponent && pOpponent->pendingUnlockHit) {
        // aerial unlock landing
        pOpponent->ApplyPendingUnlockHit();
    }

    if (!airborne && (groundBounce || tumble || slide)) {
        log (logTransitions, "ground bounce/tumble/slide!");
        // dont let stuff below see landed/grounded
        landed = false;

        // tumble is airborne while tumbling so works for both
        airborne = true;

        // use this for tumble too, 'special landing needing transition'
        bounced = true;
    }

    if (landed && knockDown) {
        isDown = true; // can't let stuff hit us on landing frame - see donkey kick into mp dp
    }

    if ( hasPushed ) {
        posX += pushX;
        log (logTransitions, "push " + std::to_string(pushX.f()));
        // 1:1 pushback for opponent during lock, and vice versa
        if (locked && pAttacker && !pAttacker->pendingUnlockHit && !pAttacker->ignoreCornerPushback) {
            pAttacker->posX += pushX;
            //log (logTransitions, "lock reflect " + std::to_string(pushX.f()));
        }
        if (!isProjectile && pOpponent && pOpponent->locked && pOpponent->pAttacker == this && !pendingUnlockHit && !pOpponent->ignoreCornerPushback) {
            pOpponent->posX += pushX;
        }

        if (touchedWall && pushBackThisFrame != Fixed(0) && pushX != Fixed(0) && pushX * pushBackThisFrame < Fixed(0)) {
            // touched the wall during pushback
            if (pAttacker && !pAttacker->noPush && !noCounterPush && !pAttacker->isProjectile) {
                pAttacker->reflectThisFrame = fixMin(fixAbs(pushX), fixAbs(pushBackThisFrame));
                if (pushX < Fixed(0)) {
                    pAttacker->reflectThisFrame *= Fixed(-1);
                }
                if (!pAttacker->ignoreCornerPushback) {
                    if (!nageKnockdown) {
                        pAttacker->posX += pAttacker->reflectThisFrame;
                    } else {
                        pAttacker->posX += hitVelX * Fixed(-1);
                        hitVelX = hitVelX + hitAccelX;
                    }
                }
                pAttacker->hitReflectVelX = hitVelX * Fixed(-1);
                pAttacker->hitReflectAccelX = hitAccelX * Fixed(-1);
                log(logTransitions, "start reflect! initial " + std::to_string(pAttacker->reflectThisFrame.f()));
            }
            hitVelX = Fixed(0);
            hitAccelX = Fixed(0);
        } else if (!parrying && (onLeftScreenWall || onRightScreenWall) && pushBackThisFrame != Fixed(0) && pushX + pushBackThisFrame == Fixed(0)) {
            // screen edge doesn't stop hitvel as long as you keep moving
            hitVelX = Fixed(0);
            hitAccelX = Fixed(0);
        }
    }

    if ((!projGoesThroughFloor || landingFlag) && (getPosY() - Fixed(landingAdjust) < Fixed(0) || landedByFloorPush || forceLanding))
    {
        // don't update hitboxes before setting posY, the current frame
        // or the box will be too high up as we're still on the falling box
        // see heave donky into lp dp
        posY = Fixed(landingAdjust);
        posOffsetY = Fixed(0);
    }

    if (landed || (bounced)) {
        // the frame you land is supposed to instantly turn into 330
        if ((resetHitStunOnLand && knockDown) || bounced) {
            log(logTransitions, "hack extra landing frame");
            AdvanceFrame(false); // only transition
        }
    }

    forceLanding = false;

    return hasPushed;
}

void Guy::DoReflect()
{
    if (warudo || (getHitStop() && !wasIgnoreHitStop)) return;

    if (pOpponent && !pOpponent->warudo && (reflectThisFrame == Fixed(0) || deferredReflect)) {
        if (hitReflectVelX != Fixed(0)) {
            if (!locked && !nageKnockdown && !ignoreCornerPushback) {
                posX = posX + hitReflectVelX;
            }

            log(logTransitions, "reflect " + std::to_string(hitReflectVelX.f()));
            reflectThisFrame = hitReflectVelX;
            Fixed prevHitVelX = hitReflectVelX;
            hitReflectVelX = hitReflectVelX + hitReflectAccelX;
            if ((hitReflectVelX * prevHitVelX) < Fixed(0) || (hitReflectAccelX != Fixed(0) && hitReflectVelX == Fixed(0))) {
                hitReflectAccelX = Fixed(0);
                hitReflectVelX = Fixed(0);
            }
        }
    }
    deferredReflect = false;
}

void Guy::ApplyPendingUnlockHit(void)
{
    HitEntry *pEntry = &pCharData->hitByID[pendingUnlockHit]->common[0];
    pOpponent->ApplyHitEffectOnResources(pEntry, this, true, false);
    pOpponent->ApplyHitEffect(pEntry, this, true, false, false, false);
    // clamp
    pOpponent->setFocus(pOpponent->focus);
    pOpponent->setGauge(pOpponent->gauge);
    if (isProjectile && pParent) {
        pParent->setFocus(pParent->focus);
        pParent->setGauge(pParent->gauge);
    } else {
        setFocus(focus);
        setGauge(gauge);
    }
    otherGuyLog(pOpponent, pOpponent->logHits, "lock hit dt " + std::to_string(pendingUnlockHit) + " dmgType " + std::to_string(pEntry->dmgType) + " moveType " + std::to_string(pEntry->moveType));
    pOpponent->locked = false;
    pendingUnlockHit = 0;
    pendingUnlockHitDelayed = false;
}

void Guy::CheckHit(Guy *pOtherGuy, std::vector<PendingHit> &pendingHitList)
{
    if (parryFreeze || ((pendingWarudo || warudo) && !tokiWaUgokidasu) || getHitStop() || (pOpponent && pOpponent->wallStopped && pOpponent->stunned)) return;
    if ( !pOtherGuy ) return;

    // might need to put this at the end if we find ordering difference, but convenient for now
    for (GuyRef minion : pOtherGuy->getMinions()) {
        CheckHit(minion, pendingHitList);
    }

    std::vector<HitBox> hitBoxes;
    std::vector<HurtBox> otherThrowBoxes;
    std::vector<HurtBox> otherHurtBoxes;
    bool hasEvaluatedThrowBoxes = false;
    bool hasEvaluatedHurtBoxes = false;

    getHitBoxes(&hitBoxes);

    for (auto const &hitbox : hitBoxes) {
        if (isProjectile && hitSpanFrames && (hitbox.type == hit || hitbox.type == projectile || hitbox.type == grab)) {
            continue;
        }
        if (isProjectile && projHitCount <= 0) {
            continue;
        }
        if (pOtherGuy->locked && pOtherGuy->pAttacker != this && !(pOtherGuy->pAttacker && pOtherGuy->pAttacker->pendingUnlockHit)) {
            // no attacks from outside the domain
            continue;
        }
        if (hitbox.type == domain && (!pOtherGuy->locked || pendingUnlockHit)) {
            // domains attacks only land in the lock. we should really check locker identity here but whatever
            continue;
        }
        if (hitbox.hitID != -1 && ((1ULL<<hitbox.hitID) & canHitID)) {
            continue;
        }
        if (hitbox.type == nullify_grab) {
            // those don't look for anything
            continue;
        }
        if (pOtherGuy->isDown && hitbox.type != domain && hitbox.type != proximity_guard) {
            continue;
        }
        bool isGrab = hitbox.type == grab;
        bool foundBox = false;
        HurtBox hurtBox = {};

        bool applyFlags = true;

        if (hitbox.type == domain) {
            applyFlags = false;
        }

        // flags didn't seem to apply to projectile prox guard boxes, but now they do?
        if (pCharData->charVersion >= 39 && isProjectile && hitbox.type == proximity_guard) {
            applyFlags = false;
        }

        if (applyFlags) {
            if (pOtherGuy->getAirborne()) {
                if (hitbox.flags & avoids_airborne) {
                    continue;
                }
            } else {
                if (hitbox.flags & avoids_standing && !pOtherGuy->getCrouching()) {
                    continue;
                }
                if (hitbox.flags & avoids_crouching && pOtherGuy->getCrouching()) {
                    continue;
                }
            }
            if (hitbox.flags & only_hits_in_combo && (pOtherGuy->hitStun == 0 || pOtherGuy->blocking)) {
                continue;
            }
            if (hitbox.flags & only_hits_in_combo_no_sibling &&
                (pOtherGuy->hitStun == 0 || pOtherGuy->blocking ||
                 (isProjectile && pOtherGuy->pAttacker != this && pOtherGuy->pAttacker != pParent))) {
                continue;
            }
            Fixed posDiff = pOtherGuy->getPosX() - getPosX();
            if (pCharData->charVersion >= 40) {
                posDiff *= getInnerDirection();
            } else {
                posDiff *= getDirection();
            }
            if (posDiff > Fixed(0)) {
                if (hitbox.flags & only_hits_behind) {
                    continue;
                }
            } else if (posDiff < Fixed(0)) {
                if (hitbox.flags & only_hits_front) {
                    continue;
                }
            }
            if (hitbox.flags & avoids_facing_opponent && !pOtherGuy->needsTurnaround()) {
                continue;
            }
            if (hitbox.flags & avoids_backturned_opponent && pOtherGuy->needsTurnaround()) {
                continue;
            }
        }

        if (isGrab) {
            bool bIgnoreHitStun = hitbox.pHitData->common[0].attr2 & (1<<7);
            // todo hack - there's a switchkey to grab people in crumple scripts instead of looking for our 'infinite hitstun'
            bool doGrab = (!pOtherGuy->getHitStun() || pOtherGuy->getHitStun() > 1000 || bIgnoreHitStun) && !pOtherGuy->throwProtectionFrames;
            if (doGrab) {
                std::vector<HitBox> otherNullifyGrabBoxes;
                bool grabNullified = false;
                struct AtemiData *pAtemiHitstop = nullptr;
                pOtherGuy->getHitBoxes(&otherNullifyGrabBoxes, nullptr, hitBoxType::nullify_grab);
                for (auto const & nullifyGrabBox : otherNullifyGrabBoxes ) {
                    if (doBoxesHit(hitbox.box, nullifyGrabBox.box)) {
                        grabNullified = true;
                        pAtemiHitstop = nullifyGrabBox.pAtemiData;
                    }
                }
                if (grabNullified) {
                    pOtherGuy->nullifiedGrabThisFrame = true;
                    if (pAtemiHitstop) {
                        if (isProjectile) {
                            addHitStop(pAtemiHitstop->targetStopProj + 1);
                            pOtherGuy->addHitStop(pAtemiHitstop->ownerStopProj + 1);
                        } else {
                            addHitStop(pAtemiHitstop->targetStop + 1);
                            pOtherGuy->addHitStop(pAtemiHitstop->ownerStop + 1);
                        }
                    }
                    continue;
                }
                if (!hasEvaluatedThrowBoxes) {
                    pOtherGuy->getHurtBoxes(nullptr, &otherThrowBoxes, nullptr);
                    hasEvaluatedThrowBoxes = true;
                }
                for (auto throwBox : otherThrowBoxes ) {
                    if (getAirborne()) {
                        if (throwBox.flags & invul_airborne_opponent) {
                            continue;
                        }
                    } else if (getCrouching()) {
                        if (throwBox.flags & invul_crouching_opponent) {
                            continue;
                        }
                    } else {
                        if (throwBox.flags & invul_standing_opponent) {
                            continue;
                        }
                    }
                    if (doBoxesHit(hitbox.box, throwBox.box)) {
                        foundBox = true;
                        hurtBox.box = throwBox.box;
                        break;
                    }
                }
            }
        } else {
            // everything except grab
            if (hitbox.type == hit || hitbox.type == projectile) {
                if (pOtherGuy->airborne && pOtherGuy->hitStun && !pOtherGuy->knockDown && !pOtherGuy->locked) {
                    // air recovery
                    continue;
                }
                if (pOtherGuy->strikeProtectionFrames) {
                    continue;
                }
            }
            if (hitbox.type == proximity_guard) {
                if (pOtherGuy->hurtBoxProxGuarded && pOtherGuy->positionProxGuarded) {
                    // already did the worst we were going to do with those
                    continue;
                }
                Fixed otherGuyPosX = pOtherGuy->getPosX();
                Fixed boxX1, boxX2;
                boxX1 = hitbox.box.x;
                boxX2 = hitbox.box.x + hitbox.box.w;
                if (otherGuyPosX >= boxX1 && otherGuyPosX < boxX2) {
                    pOtherGuy->positionProxGuarded = true;
                }
            }
            if (hitbox.type == domain) {
                // todo maybe filter by grab target?
                foundBox = true;
            } else if (hitbox.type == hit || hitbox.type == projectile || hitbox.type == proximity_guard || hitbox.type == direct_damage) {
                // those want hurtboxes
                if (!hasEvaluatedHurtBoxes) {
                    pOtherGuy->getHurtBoxes(&otherHurtBoxes, nullptr);
                    hasEvaluatedHurtBoxes = true;
                }
                for (auto const&hurtbox : otherHurtBoxes ) {
                    if (hitbox.type == hit && hurtbox.flags & invul_hit) {
                        continue;
                    }
                    if (hitbox.type == projectile && hurtbox.flags & invul_projectile) {
                        continue;
                    }
                    if (getAirborne()) {
                        if (hurtbox.flags & invul_airborne_opponent) {
                            continue;
                        }
                    } else if (getCrouching()) {
                        if (hurtBox.flags & invul_crouching_opponent) {
                            continue;
                        }
                    } else {
                        if (hurtBox.flags & invul_standing_opponent) {
                            continue;
                        }
                    }

                    if (hitbox.type == proximity_guard) {
                        if (!pOtherGuy->hurtBoxProxGuarded) {
                            // prox guard boxes only consider x extents
                            if (doBoxesHitXAxis(hitbox.box, hurtbox.box)) {
                                pOtherGuy->hurtBoxProxGuarded = true;
                                // nothing else to do but mark
                            }
                        }
                    } else {
                        if (doBoxesHit(hitbox.box, hurtbox.box)) {
                            hurtBox = hurtbox;
                            foundBox = true;

                            //log(logHits, "foundbox");
                            break;
                        }
                    }
                }
            } else if (hitbox.type == screen_freeze) {
                // those want other screen_freeze boxes
                // those tend to come in 1s so probably not worth trying to recycle the vec?
                std::vector<HitBox> otherFreezeBoxes;
                pOtherGuy->getHitBoxes(&otherFreezeBoxes, nullptr, hitBoxType::screen_freeze);
                for (auto const & freezeBox : otherFreezeBoxes ) {
                    if (doBoxesHit(hitbox.box, freezeBox.box)) {
                        parryFreeze += 61;
                        pOtherGuy->parryFreeze += 61;

                        if (hitbox.hitID != -1) {
                            canHitID |= 1ULL << hitbox.hitID;
                        }
                        if (freezeBox.hitID != -1) {
                            pOtherGuy->canHitID |= 1ULL << freezeBox.hitID;
                        }
                    }
                }
            } else if (hitbox.type == clash) {
                // those want other clash boxes
                std::vector<HitBox> otherClashBoxes;
                pOtherGuy->getHitBoxes(&otherClashBoxes, nullptr, hitBoxType::clash);
                for (auto const & clashBox : otherClashBoxes ) {
                    if (doBoxesHit(hitbox.box, clashBox.box)) {
                        // in reality there is one more frame of hitstop but movement mysteriously starts 1f before hitstop ends
                        // we do one frame less of hitstop and we hold here for 1f, which equates to the same thing (right???)
                        ApplyHitEffect(&clashBox.pHitData->param[0], pOtherGuy, false, false, false, false, false, true);
                        addHitStop(clashBox.pHitData->param[0].hitStopTarget+1);
                        currentFrameFrac -= Fixed(1);

                        pOtherGuy->ApplyHitEffect(&hitbox.pHitData->param[0], this, false, false, false, false, false, true);
                        pOtherGuy->addHitStop(hitbox.pHitData->param[0].hitStopTarget+1);
                        pOtherGuy->currentFrameFrac -= Fixed(1);

                        if (hitbox.hitID != -1) {
                            canHitID |= 1ULL << hitbox.hitID;
                        }

                        if (clashBox.hitID != -1) {
                            pOtherGuy->canHitID |= 1ULL << clashBox.hitID;
                        }
                    }
                }
            } else if (hitbox.type == destroy_projectile) {
                if (pOtherGuy->isProjectile && pOtherGuy->pCurrentAction && pOtherGuy->pCurrentAction->pProjectileData) {
                    std::vector<Box> otherPushBoxes;
                    pOtherGuy->getPushBoxes(&otherPushBoxes);
                    for (auto const & pushBox : otherPushBoxes) {
                        if (doBoxesHit(hitbox.box, pushBox)) {
                            // some logic duped with proj clashes from ::Push here

                            int clashHitStop = 8;

                            // todo maybe that's the id - they probably all use 3 for now
                            if (pOtherGuy->pCurrentAction->pProjectileData->clashPriority < 3) {
                                pOtherGuy->projHitCount--;
                            }

                            if (pOtherGuy->pCurrentAction->pProjectileData->hitStopToParent && pOtherGuy->pParent) {
                                pOtherGuy->pParent->addHitStop(clashHitStop+1);
                            }
                            pOtherGuy->addHitStop(clashHitStop+1);
                            addHitStop(clashHitStop+1);

                            pOtherGuy->hitSpanFrames = pOtherGuy->pCurrentAction->pProjectileData->hitSpan;
                            pOtherGuy->steerDisabledFrames = pOtherGuy->pCurrentAction->pProjectileData->hitDisableMovementFrames;

                            if (hitbox.hitID != -1) {
                                canHitID |= 1ULL << hitbox.hitID;
                            }
                        }
                    }
                }
            }
        }

        if (foundBox) {
            if (hitbox.type != hit && hitbox.type != projectile && hitbox.type != grab && hitbox.type != domain && hitbox.type != direct_damage) {
                // not supposed to get through!
                exit(0);
                log(logErrors, "wtf! " + std::to_string(hitbox.type));
                continue;
            }

            if (pOtherGuy->isProjectile) {
                // we can't actually hit projectiles, but we'll mark them hit for the appropriate branch
                pOtherGuy->comboHits++;
                continue;
            }

            hitEntryFlags hitEntryFlag = stand;

            bool otherGuyAirborne = pOtherGuy->getAirborne();

            if (pOtherGuy->counterState || (forceCounter && pOtherGuy->comboHits == 0 && !pOtherGuy->wasHit)) {
                hitEntryFlag = (hitEntryFlags)(hitEntryFlag | counter);
            }
            // the force from the UI doesn't do the right thing for multi hit moves like hands ATM
            if (pOtherGuy->punishCounterState || (forcePunishCounter && pOtherGuy->comboHits == 0 && !pOtherGuy->wasHit)) {
                hitEntryFlag = (hitEntryFlags)(hitEntryFlag | punish_counter);
            }

            if (hitbox.flags & multi_counter) {
                if (lastHitCounter) {
                    hitEntryFlag = (hitEntryFlags)(hitEntryFlag | counter);
                }
                if (lastHitPunishCounter) {
                    hitEntryFlag = (hitEntryFlags)(hitEntryFlag | punish_counter);
                }
            }

            bool otherGuyHit = pOtherGuy->hitStun && !pOtherGuy->blocking;
            bool otherGuyCanBlock = pOtherGuy->canAct() || pOtherGuy->blocking;
            // can block special status (some stances?)
            if (pOtherGuy->canBlock) {
                otherGuyCanBlock = true;
            }
            // but parry recovery is magic?!
            if (pOtherGuy->currentAction == 482) {
                otherGuyCanBlock = true;
            }
            // empty jump landing also magic
            if (pOtherGuy->currentAction == 39 || pOtherGuy->currentAction == 40 || pOtherGuy->currentAction == 41) {
                otherGuyCanBlock = true;
            }
            if (!crossUpProtection) {
                if (!(pOtherGuy->currentInput & BACK)) {
                    otherGuyCanBlock = false;
                }
            } else {
                if (!(pOtherGuy->currentInput & BACK) && !(pOtherGuy->currentInput & FORWARD)) {
                    otherGuyCanBlock = false;
                }
            }
            if (otherGuyAirborne || otherGuyHit || isGrab) {
                otherGuyCanBlock = false;
            }
            if (hitbox.type == direct_damage) {
                otherGuyCanBlock = false;
            }
            bool blocked = false;
            bool parried = false;
            if (!pOtherGuy->locked) {
                if (pOtherGuy->parrying && !isGrab) {
                    parried = true;
                } else if (!isGrab && (pOtherGuy->blocking || otherGuyCanBlock)) {
                    blocked = true;
                }
            }

            if (hitbox.flags & overhead && (pOtherGuy->currentInput & (DOWN))) {
                blocked = false;
            }
            if (hitbox.flags & low && (pOtherGuy->currentInput & (DOWN)) != DOWN) {
                blocked = false;
            }

            if (blocked || parried) {
                hitEntryFlag = pOtherGuy->burnout ? special : block;
            }

            // apply those modifiers on top of the block base if needed
            // todo find test for block+crouch
            if (pOtherGuy->getCrouching()) {
                hitEntryFlag = (hitEntryFlags)(hitEntryFlag | crouch);
            }
            if (otherGuyAirborne) {
                hitEntryFlag = (hitEntryFlags)(hitEntryFlag | air);
            }

            if (hitbox.type == domain && !pOtherGuy->locked) {
                // domain only when locked, other things can hit during lock
                continue;
            }

            HitEntry *pHitEntry = nullptr;
            bool bombBurst = false;

            if (!hitbox.pHitData) {
                continue;
            }
            HitData *pHitData = hitbox.pHitData;

            if (isGrab) {
                pHitEntry = &pHitData->common[0];
            } else if (parried) {
                pHitEntry = &pHitData->common[4];
            } else {
                pHitEntry = &pHitData->param[hitEntryFlag];
            }

            // if bomb burst and found a bomb, use the next hit ID instead
            bool shiftHitID = pHitEntry->bombBurst && pOpponent->debuffTimer;
            if (pHitEntry->attr1 & (1<<16) && pOpponent->poisoned) {
                shiftHitID = true;
            }
            if (shiftHitID) {
                bombBurst = true;
                int nextHitID = pHitData->id + 1;
                auto bombHitIt = pCharData->hitByID.find(nextHitID);
                if (bombHitIt != pCharData->hitByID.end()) {
                    pHitData = bombHitIt->second;
                    pHitEntry = &pHitData->param[hitEntryFlag];
                }
            }

            int juggleLimit = pHitEntry->juggleLimit;
            if (wasDrive) {
                juggleLimit += 3;
            }
            if (hitbox.type != domain && pOtherGuy->getAirborne() && pOtherGuy->juggleCounter > juggleLimit) {
                continue;
            }

            if (hitbox.hitID != -1) {
                canHitID |= 1ULL << hitbox.hitID;
            }

            // juggle was the last thing to check, hit is valid
            pendingHitList.push_back({
                this, pOtherGuy, hitbox, hurtBox, pHitEntry,
                hitEntryFlag, hitbox.pHitData ? hitbox.pHitData->id : 0, blocked, parried, bombBurst
            });
        }
    }

    if (isProjectile && !obeyHitID) {
        canHitID &=~((1 << 15) - 1);
    }

    if (pendingUnlockHit) {
        // really we should save the lock target, etc.
        if (pOpponent) {
            HitEntry *pEntry = &pCharData->hitByID[pendingUnlockHit]->common[0];
            bool bounceRelease = pEntry->throwRelease != 3 && pEntry->floorTime != 0 && pEntry->jimenBound && pEntry->moveDestY == 0;
            bool wantsUnlockDelay = bounceRelease;
            if (isProjectile) {
                // todo i guess there's a sequencing thing where minions play after both guys?
                wantsUnlockDelay = true;
                bounceRelease = false;
            }
            if (pEntry->throwRelease == 3 && pOpponent->airborne) {
                // will apply on landing in worldphysics
            } else if (bounceRelease && pEntry->dmgType != 21) {
                // todo is it really us that induce this landing here?
                pOpponent->posY = Fixed(0);
                pOpponent->posOffsetY = Fixed(0);
                pOpponent->airborne = false;
                ApplyPendingUnlockHit();
                pOpponent->steerDisabledFrames = 1;
                pOpponent->velocityX -= pOpponent->accelX;
                pOpponent->velocityY -= pOpponent->accelY;
                // we seem to be the only ones pushed away here
                pOpponent->ignoreBodyPush = true;
                Push(pOpponent);
            } else if (pendingUnlockHitDelayed || !wantsUnlockDelay) {
                ApplyPendingUnlockHit();
            } else if (!pendingUnlockHitDelayed && wantsUnlockDelay) {
                pendingUnlockHitDelayed = true;
            }
        } else {
            pendingUnlockHit = 0;
        }
    }
}

AtemiData *Guy::findAtemi(int atemiID)
{
    auto it = pCharData->atemiByID.find(atemiID);
    if (it != pCharData->atemiByID.end()) {
        return it->second;
    }
    return nullptr;
}

void ResolveHits(Simulation *pSim, std::vector<PendingHit> &pendingHitList)
{
    std::unordered_set<Guy *> attackers;
    std::unordered_set<Guy *> hitGuys;
    std::unordered_set<Guy *> clampGuys;

    for (auto &pendingHit : pendingHitList) {
        HitBox &hitBox = pendingHit.hitBox;
        HurtBox &hurtBox = pendingHit.hurtBox;
        HitEntry *pHitEntry = pendingHit.pHitEntry;
        Guy *pOtherGuy = pendingHit.pGuyGettingHit;
        Guy *pGuy = pendingHit.pGuyHitting;
        hitEntryFlags hitEntryFlag = pendingHit.hitEntryFlag;

        // we might have queued a projectile hit before projectile got projectile-destroyed-box
        if (pGuy->getHitStop()) {
            continue;
        }

        bool trade = false;
        PendingHit tradeHit = {};
        for (auto &otherPendingHit : pendingHitList) {
            if (otherPendingHit.pGuyGettingHit == pGuy && !otherPendingHit.pGuyHitting->getHitStop()) {
                otherGuyLog(pOtherGuy, pOtherGuy->logHits, "trade!");
                trade = true;
                // todo see simultaneous hit question thing below
                tradeHit = otherPendingHit;
                break;
            }
        }

        // for now don't hit the same guy twice
        // todo figure out what happens when two simultaneous hits happen
        if (hitBox.type != direct_damage && hitGuys.find(pOtherGuy) != hitGuys.end()) {
            //continue;
        } else {
            hitGuys.insert(pOtherGuy);
        }

        attackers.insert(pGuy);

        bool isGrab = hitBox.type == grab;

        // todo make this configurable pluggable rule
        if (isGrab && trade && tradeHit.hitBox.type == hit) {
            // strike loses vs. throw
            continue;
        }

        // todo sf5 style normal priority system could also go here

        bool hitFlagToParent = false;
        bool hitStopToParent = false;
        if (pGuy->isProjectile && pGuy->pCurrentAction && pGuy->pCurrentAction->pProjectileData && pGuy->pParent) {
            // either this means "to both" - current code or touch branch checks different
            // flags - mai charged fan has a touch branch on the proj but sets this flag
            // also used by double geyser where the player has a trigger condition
            // todo checking touch branch on player would disambiguate
            hitFlagToParent = pGuy->pCurrentAction->pProjectileData->hitFlagToParent;
            hitStopToParent = pGuy->pCurrentAction->pProjectileData->hitStopToParent;

            // if the parent has done another move isnce then, don't send them hitflags
            if (pGuy->pParent && pGuy->parentActionIDAtSpawn != pGuy->pParent->currentAction) {
                hitFlagToParent = false;
                hitStopToParent = false;
                // todo is the shotkey that advances scaling mutually exclusive with hitflagtoparent?
                // maybe need triggerID too
            }
        }

        if (pendingHit.blocked || pendingHit.parried) {
            pOtherGuy->blocking = true;
        }

        if (hitBox.hitID >= 0 && hitBox.hitID < 16) {
            pGuy->touchedIDsThisMove |= 1 << hitBox.hitID;
            if (hitFlagToParent) pGuy->pParent->touchedIDsThisMove |= 1 << hitBox.hitID;
        }

        if (pendingHit.blocked) {
            pGuy->hasBeenBlockedThisFrame = true;
            if (hitFlagToParent) pGuy->pParent->hasBeenBlockedThisFrame = true;
            pGuy->hasBeenBlockedThisMove = true;
            if (hitFlagToParent) pGuy->pParent->hasBeenBlockedThisMove = true;
            otherGuyLog(pOtherGuy, pOtherGuy->logHits, "block!");
        }

        if (pendingHit.parried) {
            pGuy->hasBeenParriedThisFrame = true;
            if (hitFlagToParent) pGuy->pParent->hasBeenParriedThisFrame = true;
            pGuy->hasBeenParriedThisMove = true;
            if (hitFlagToParent) pGuy->pParent->hasBeenParriedThisMove = true;
            pGuy->hasBeenPerfectParriedThisFrame = false;
            if (hitFlagToParent) pGuy->pParent->hasBeenPerfectParriedThisFrame = false;
            pGuy->hasBeenPerfectParriedThisMove = false;
            if (hitFlagToParent) pGuy->pParent->hasBeenPerfectParriedThisMove = false;
            otherGuyLog(pOtherGuy, pOtherGuy->logHits, "parry!");

            pOtherGuy->successfulParry = true;
            pOtherGuy->subjectToParryRecovery = false;
        }

        bool hitArmor = false;
        bool hitAtemi = false;
        if (hurtBox.flags & armor && hurtBox.pAtemiData && !(pendingHit.hitBox.flags & ignore_armor)) {
            hitArmor = true;
            pGuy->hitArmorThisFrame = true;
            if (hitFlagToParent) pGuy->pParent->hitArmorThisFrame = true;
            pGuy->hitArmorThisMove = true;
            if (hitFlagToParent) pGuy->pParent->hitArmorThisMove = true;
            AtemiData *pAtemi = hurtBox.pAtemiData;
            auto atemiIDString = std::to_string(pAtemi->id);

            if (pOtherGuy->currentArmor != pAtemi) {
                pOtherGuy->armorHitsLeft = pAtemi->resistLimit + 1;
                pOtherGuy->currentArmor = pAtemi;
            }
            if (pOtherGuy->currentArmor == pAtemi) {
                pOtherGuy->armorHitsLeft--;
                if (pOtherGuy->armorHitsLeft <= 0) {
                    hitArmor = false;
                    if (pOtherGuy->armorHitsLeft == 0) {
                        otherGuyLog(pOtherGuy, pOtherGuy->logHits, "armor break!");
                    }
                } else {
                    pOtherGuy->armorThisFrame = true;
                    // hit stop will be replaced/added down
                    otherGuyLog(pOtherGuy, pOtherGuy->logHits, "armor hit! atemi id " + atemiIDString);
                }
            }
        }

        if (hurtBox.flags & atemi && !(pendingHit.hitBox.flags & ignore_atemi)) {
            // like armor except onthing really happens beyond setting the flag
            hitArmor = true;
            hitAtemi = true;
            pGuy->hitAtemiThisFrame = true;
            if (hitFlagToParent) pGuy->pParent->hitAtemiThisFrame = true;
            pGuy->hitAtemiThisMove = true;
            if (hitFlagToParent) pGuy->pParent->hitAtemiThisMove = true;
            pOtherGuy->atemiThisFrame = true;

            // // is that hardcoded on atemi? not sure if the number is right
            // pGuy->addHitStop(13+1);
            // pOtherGuy->addHitStop(13+1);

            otherGuyLog(pOtherGuy, pOtherGuy->logHits, "atemi hit!");
        }

        if (hitArmor || hitAtemi) {
            // undo conter/PC if hit armor
            hitEntryFlag = (hitEntryFlags)(hitEntryFlag & ~(punish_counter|counter));
            pHitEntry = &hitBox.pHitData->param[hitEntryFlag];
        }

        if (hitArmor && !hitAtemi) {
            StyleData &attackerStyleData = pGuy->pCharData->styles[pGuy->styleInstall];
            int armorBaseDamage = pHitEntry->dmgValue * attackerStyleData.attackScale / 100;
            //otherGuyLog(pOtherGuy, true, std::to_string(pHitEntry->dmgValue) + " " + std::to_string(hurtBox.pAtemiData->damageRatio));
            pOtherGuy->health -= armorBaseDamage * hurtBox.pAtemiData->damageRatio / 100;
            pOtherGuy->recoverableHealth += armorBaseDamage * hurtBox.pAtemiData->recoverRatio / 100;
            pOtherGuy->recoverableHealthCooldown = 120;
            // we don't call ApplyHitEffect so do this by hand?
            pOtherGuy->comboHits += pHitEntry->comboAdd;

            Guy *pResourceGuy = pGuy;
            if (pGuy->isProjectile) {
                pResourceGuy = pGuy->pParent;
            }
            // set resources directly, will be clamped later for trades

            // focus hitter
            if (!pResourceGuy->driveRushCancel && !pOtherGuy->driveScaling) {
                int scaledFocusGain = pHitEntry->focusGainOwn;
                if (pOtherGuy->perfectScaling) {
                    scaledFocusGain = scaledFocusGain * 50 / 100;
                }
                pResourceGuy->focus += scaledFocusGain;
            }

            // super target
            int scaledSuperGain = pHitEntry->superGainTarget;
            if (pOtherGuy->perfectScaling) {
                scaledSuperGain = scaledSuperGain * 80 / 100;
            }
            scaledSuperGain = scaledSuperGain * pOtherGuy->pCharData->styles[pOtherGuy->styleInstall].gaugeGainRatio / 100;
            scaledSuperGain = scaledSuperGain * hurtBox.pAtemiData->superRatio / 100;
            pOtherGuy->gauge += scaledSuperGain;

            // super hitter
            StyleData &style = pResourceGuy->pCharData->styles[pResourceGuy->styleInstall];
            scaledSuperGain = pHitEntry->superGainOwn * style.gaugeGainRatio / 100;
            if (pOtherGuy->perfectScaling) {
                scaledSuperGain = scaledSuperGain * 80 / 100;
            }
            scaledSuperGain = scaledSuperGain * pResourceGuy->superGainScaling / 100;
            pResourceGuy->gauge += scaledSuperGain;

            clampGuys.insert(pOtherGuy);
            clampGuys.insert(pResourceGuy);
        }

        if (hitArmor || hitAtemi) {
            // hitstop comes from block entry??
            pHitEntry = &hitBox.pHitData->param[block];
        }

        int destX = pHitEntry->moveDestX;
        int destY = pHitEntry->moveDestY;
        int hitHitStun = pHitEntry->hitStun;
        int dmgType = pHitEntry->dmgType;
        int moveType = pHitEntry->moveType;
        int attr0 = pHitEntry->attr0;
        int hitMark = pHitEntry->hitmark;

        // not hitstun for initial grab hit as we dont want to recover during the lock
        bool applyHit = !isGrab;
        if (hitBox.type == direct_damage) {
            // don't count in combos/etc, just apply DT
            applyHit = false;
        }

        // grab or hitgrab
        bool hitGrab = (pHitEntry->attr2 & (1<<1));
        if (trade) {
            // just apply the hit on trade
            hitGrab = false;
        }
        if (pendingHit.blocked || pendingHit.parried) {
            // and on block
            hitGrab = false;
        }
        if ((isGrab || hitGrab) && hitBox.type != domain) {
            pGuy->grabbedThisFrame = true;
            if (hitFlagToParent) {
                pGuy->pParent->grabbedThisFrame = true;
                if (hitGrab) {
                    // just hitgrab because normal catch branch happens next frame somehow?
                    // only hit branch seems ot be instant
                    attackers.insert(pGuy->pParent);
                    hitStopToParent = true;
                }
            }
            if (pHitEntry->attr2 & (1<<0)) {
                pGuy->normalGrabbedThisFrame = true;
                if (hitFlagToParent) pGuy->pParent->normalGrabbedThisFrame = true;
            }
            if (pHitEntry->attr2 & (1<<7)) {
                pGuy->hitStunGrabbedThisFrame = true;
                if (hitFlagToParent) pGuy->pParent->hitStunGrabbedThisFrame = true;
            }
        }

        int hitStopSelf = pHitEntry->hitStopOwner;
        int hitStopTarget = pHitEntry->hitStopTarget;
        if (isGrab || hitStopTarget == -1) {
            hitStopTarget = hitStopSelf;
        }
        if (isGrab && pGuy->isProjectile) {
            // not sure what's up with that, seems redundant with hitstop to parent flag?
            hitStopSelf = 0;
            hitStopTarget = 0;
        }

        if (pendingHit.parried && pGuy->pSim->frameCounter - pOtherGuy->lastParryFrame < 2 && pOtherGuy->pLastTrigger && pOtherGuy->pLastTrigger->flags & (1ULL<<40)) {
            // perfect
            bool parryAsStrike = hitBox.type == hit;
            if (pGuy->isProjectile && pGuy->pCurrentAction->pProjectileData && pGuy->pCurrentAction->pProjectileData->flags & (1<<30)) {
                parryAsStrike = true;
            }
            bool didPerfect = true;
            if (parryAsStrike) {
                bool semiPerfect = false;
                if (pOtherGuy->pCharData->charVersion >= 30 && !(hitBox.flags & low) && (pOtherGuy->currentInput & (DOWN+BACK)) != BACK) {
                    semiPerfect = true;
                }
                if (pOtherGuy->pCharData->charVersion >= 30 && hitBox.flags & low && (pOtherGuy->currentInput & (DOWN+BACK)) != DOWN+BACK) {
                    semiPerfect = true;
                }
                if (pOtherGuy->pCharData->charVersion >= 55 && pGuy->pLastTrigger &&
                    (pGuy->pLastTrigger->flags & (1ULL<<16)) && !(pGuy->pLastTrigger->flags & (1ULL<<39))) {
                    // drive impact always gets demoted to semi now
                    // todo better way to identify? 16 in on both DI and DR, 39 only on DR (blockstun cancel)
                    semiPerfect = true;
                }
                if (semiPerfect) { // demoted to regular parry
                    didPerfect = false;
                    pOtherGuy->focus += 3000;
                    otherGuyLog(pOtherGuy, pOtherGuy->logHits, "semi-perfect!");
                } else {
                    hitStopSelf = 0;
                    hitStopTarget = 1;
                    for (auto guy : pGuy->pSim->everyone) {
                        guy->parryFreeze = 61;
                    }
                    pOtherGuy->pOpponent->perfectScaling = true;
                    otherGuyLog(pOtherGuy, pOtherGuy->logHits, "perfect strike!");
                }
            } else { // projectile pp
                hitStopSelf = 9 + 1;
                hitStopTarget = 9 + 1;
                pOtherGuy->parryHoldFreebieFrames = 13; // ?
                pOtherGuy->pOpponent->perfectScaling = true;
                otherGuyLog(pOtherGuy, pOtherGuy->logHits, "perfect proj!");
            }
            if (didPerfect) {
                pGuy->hasBeenPerfectParriedThisFrame = true;
                if (hitFlagToParent) pGuy->pParent->hasBeenPerfectParriedThisFrame = true;
                pGuy->hasBeenPerfectParriedThisMove = true;
                if (hitFlagToParent) pGuy->pParent->hasBeenPerfectParriedThisMove = true;
            }
        }

        int wasComboHits = pOtherGuy->comboHits;

        pOtherGuy->lastHitType = hitBox.type;
        if (hitEntryFlag & counter) {
            // not really last hit since we only or it in
            // todo figure out which way is correct - resetting it seems to change some terry rounds
            pGuy->lastHitCounter = true;
            if (hitFlagToParent) pGuy->pParent->lastHitCounter = true;
        }
        if ((hitEntryFlag & punish_counter) == punish_counter) {
            pGuy->lastHitPunishCounter = true;
            if (hitFlagToParent) pGuy->pParent->lastHitPunishCounter = true;
        }
        pOtherGuy->comboHitTypeMask |= 1<<hitBox.type;

        if (!hitArmor) {
            if (!pendingHit.blocked && !pendingHit.parried) {
                pOtherGuy->blocking = false;
            }
            if (!pendingHit.parried) {
                pOtherGuy->parrying = false;
            }
            bool otherGuyWasBurnout = pOtherGuy->burnout;
            if (applyHit && pOtherGuy->locked && pOtherGuy->throwRelease == 3 && pOtherGuy->pOpponent && pOtherGuy->pOpponent->pendingUnlockHit) {
                // hit out of unlock juggle
                pOtherGuy->pOpponent->pendingUnlockHit = 0;
                pOtherGuy->locked = false;
            }
            pOtherGuy->ApplyHitEffectOnResources(pHitEntry, pGuy, applyHit, isGrab);
            HitEntry clonedEntry;
            bool justBurnedOutFromBlockedHit = false;
            // todo can there be a trade there where the other hits regain enough focus to not burn out?
            if (pOtherGuy->focus < 0 && !otherGuyWasBurnout && hitEntryFlag & block) {
                hitEntryFlags newHitFlag = (hitEntryFlags)(hitEntryFlag & ~block);
                newHitFlag = (hitEntryFlags)(newHitFlag | special);
                pHitEntry = &hitBox.pHitData->param[newHitFlag];
                hitEntryFlag = newHitFlag;
                justBurnedOutFromBlockedHit = true;
            }
            if (hitEntryFlag & special && !(hitEntryFlag & counter)) {
                // stupid, but apparently burnout block takes pushback value from normal block???
                hitEntryFlags newHitFlag = (hitEntryFlags)(hitEntryFlag & ~special);
                newHitFlag = (hitEntryFlags)(newHitFlag | block);
                clonedEntry = *pHitEntry;
                clonedEntry.moveTime = hitBox.pHitData->param[newHitFlag].moveTime;
                clonedEntry.moveDestX = hitBox.pHitData->param[newHitFlag].moveDestX;
                if (justBurnedOutFromBlockedHit) {
                    // no hitstun penalty yet ?
                    clonedEntry.hitStun = hitBox.pHitData->param[newHitFlag].hitStun;
                }
                pHitEntry = &clonedEntry;
            }
            pOtherGuy->ApplyHitEffect(pHitEntry, pGuy, applyHit, pGuy->grabbedThisFrame, pGuy->wasDrive, hitBox.type == domain, trade, false, &hurtBox);

            if (pendingHit.parried) {
                pGuy->hitVelX = -pOtherGuy->hitVelX;
                pGuy->hitAccelX = -pOtherGuy->hitAccelX;

                // find the parry gains in common[0], weird
                pOtherGuy->focus += hitBox.pHitData->common[0].parryGain;

                pOtherGuy->focusRegenCooldown = 20;
                pOtherGuy->focusRegenCooldownFrozen = true;
            }

            if (pGuy->isProjectile) {
                clampGuys.insert(pGuy->pParent);
            } else {
                clampGuys.insert(pGuy);
            }
            clampGuys.insert(pOtherGuy);
        }

        if (pOtherGuy->forceKnockDownState && !wasComboHits) {
            if (hitStopSelf) {
                hitStopSelf += 5;
            }
            if (hitStopTarget) {
                hitStopTarget += 5;
            }
        }

        bool tradeHitStop = trade;
        if (hitBox.type != hit || tradeHit.hitBox.type != hit) {
            tradeHitStop = false;
        }
        if (hurtBox.flags & armor || tradeHit.hurtBox.flags & armor) {
            // todo that won't work for armor break, we need to compute that stuff ahead of trade maybe
            tradeHitStop = false;
        }
        if (tradeHitStop) {
            // todo not for projectile trades? weird
            if (hitStopSelf<15) {
                hitStopSelf = 15;
            }
            if (hitStopTarget<15) {
                hitStopTarget = 15;
            }
        }
        if (hitArmor && !hitAtemi) {
            if (pGuy->isProjectile) {
                if (hurtBox.pAtemiData->ownerStopProj != -1) {
                    hitStopTarget = hurtBox.pAtemiData->ownerStopProj;
                }
                if (hurtBox.pAtemiData->targetStopProj != -1) {
                    hitStopSelf = hurtBox.pAtemiData->targetStopProj;
                }
                hitStopTarget += hurtBox.pAtemiData->ownerStopAddProj;
                hitStopSelf += hurtBox.pAtemiData->targetStopAddProj;
            } else {
                if (hurtBox.pAtemiData->ownerStop != -1) {
                    hitStopTarget = hurtBox.pAtemiData->ownerStop;
                }
                if (hurtBox.pAtemiData->targetStop != -1) {
                    hitStopSelf = hurtBox.pAtemiData->targetStop;
                }
                hitStopTarget += hurtBox.pAtemiData->ownerStopAdd;
                hitStopSelf += hurtBox.pAtemiData->targetStopAdd;
            }
        }

        if (hitBox.type != direct_damage) {
            Box hitIntersection;
            hitIntersection.x = fixMax(hitBox.box.x, hurtBox.box.x);
            hitIntersection.y = fixMax(hitBox.box.y, hurtBox.box.y);
            hitIntersection.w = fixMin(hitBox.box.x + hitBox.box.w, hurtBox.box.x + hurtBox.box.w) - hitIntersection.x;
            hitIntersection.h = fixMin(hitBox.box.y + hitBox.box.h, hurtBox.box.y + hurtBox.box.h) - hitIntersection.y;

            float hitMarkerOffsetX = hitIntersection.x.f() + hitIntersection.w.f() - pOtherGuy->getPosX().f();
            if (pGuy->direction < Fixed(0)) {
                hitMarkerOffsetX = hitIntersection.x.f() - pOtherGuy->getPosX().f();
            }
            float hitMarkerOffsetY = (hitIntersection.y.f() + (hitIntersection.h.f() / 2.0f)) - pOtherGuy->getPosY().f();
            int hitMarkerType = 1;
            float hitMarkerRadius = 35.0f;
            if (pGuy->hasBeenBlockedThisFrame) {
                hitMarkerType = 2;
                hitMarkerRadius = 30.0f;
            } else if (pGuy->hasBeenParriedThisFrame) {
                hitMarkerType = 2;
                hitMarkerRadius = pGuy->hasBeenPerfectParriedThisFrame ? 100.0f : 60.0f;
            } else if ((hitEntryFlag & punish_counter) == punish_counter) {
                hitMarkerRadius = 45.0f;
            }
            int hitSeed = pGuy->pSim->frameCounter + int(hitMarkerOffsetX + hitMarkerOffsetY);
            if (pGuy->pSim != &defaultSim) {
                FrameEvent event;
                event.type = FrameEvent::Hit;
                event.hitEventData.targetID = pOtherGuy->getUniqueID();
                event.hitEventData.x = hitMarkerOffsetX;
                event.hitEventData.y = hitMarkerOffsetY;
                event.hitEventData.radius = hitMarkerRadius;
                event.hitEventData.hitType = hitMarkerType;
                event.hitEventData.seed = hitSeed;
                event.hitEventData.dirX = pGuy->direction.f();
                event.hitEventData.dirY = 0.0f;
                pGuy->pSim->getCurrentFrameEvents().push_back(event);
            } else {
                addHitMarker({hitMarkerOffsetX,hitMarkerOffsetY,hitMarkerRadius,pOtherGuy,hitMarkerType, 0, 10, hitSeed, pGuy->direction.f(), 0.0f});
            }
        }

        if (pGuy->isProjectile && hitBox.type != direct_damage) {
            pGuy->projHitCount--;
            if (pGuy->pCurrentAction->pProjectileData) {
                // mmmm
                //hitStopSelf += pGuy->pCurrentAction->pProjectileData->extraHitStop;
                pGuy->hitSpanFrames = pGuy->pCurrentAction->pProjectileData->hitSpan;
                pGuy->steerDisabledFrames = pGuy->pCurrentAction->pProjectileData->hitDisableMovementFrames;
            }
        }

        if (!pOtherGuy->blocking && !hitArmor) {
            if ((hitEntryFlag & punish_counter) == punish_counter) {
                pGuy->punishCounterThisFrame = true;
                if (hitFlagToParent) pGuy->pParent->punishCounterThisFrame = true;
                pGuy->hitPunishCounterThisMove = true;
                if (hitFlagToParent) pGuy->pParent->hitPunishCounterThisMove = true;
            }
            if (hitEntryFlag & counter) {
                pGuy->hitCounterThisMove = true;
                if (hitFlagToParent) pGuy->pParent->hitCounterThisMove = true;
            }
            if (hitBox.type != domain && hitBox.type != direct_damage) {
                pGuy->hitThisFrame = true;
                if (hitFlagToParent) pGuy->pParent->hitThisFrame = true;
                pGuy->hitThisMove = true;
                if (hitFlagToParent) pGuy->pParent->hitThisMove = true;
                if (hitBox.hitID >= 0 && hitBox.hitID < 16) {
                    pGuy->hitIDsThisMove |= 1 << hitBox.hitID;
                    if (hitFlagToParent) pGuy->pParent->hitIDsThisMove |= 1 << hitBox.hitID;
                }
            }

            int dmgKind = pHitEntry->dmgKind;

            if (dmgKind == 11) {
                pGuy->DoInstantAction(592); // IMM_VEGA_BOMB
            }

            if (pendingHit.bombBurst) {
                pOtherGuy->debuffTimer = 0;
                pOtherGuy->poisoned = false;
            }
        }
        otherGuyLog(pOtherGuy, pOtherGuy->logHits, "hit type " + std::to_string(hitBox.type) + " hitID " + std::to_string(hitBox.hitID) +
            " dt " + std::to_string(pendingHit.hitDataID) + "/" + std::to_string(hitEntryFlag) + " destX " + std::to_string(destX) + " destY " + std::to_string(destY) +
            " hitStun " + std::to_string(hitHitStun) + " dmgType " + std::to_string(dmgType) +
            " moveType " + std::to_string(moveType) );
        otherGuyLog(pOtherGuy, pOtherGuy->logHits, "attr0 " + std::to_string(attr0) + "hitmark " + std::to_string(hitMark));

        if (hitStopSelf > 0) {
            if (hitStopToParent) {
                pGuy->pParent->addHitStop(hitStopSelf+1);
                // todo is it instead of to self? :/
            }
            pGuy->addHitStop(hitStopSelf+1);
        }
        if (hitStopTarget > 0) {
            if (pOtherGuy->isProjectile && pOtherGuy->pCurrentAction && pOtherGuy->pCurrentAction->pProjectileData && pOtherGuy->pParent) {
                if (pOtherGuy->pCurrentAction->pProjectileData->hitStopToParent) {
                    pOtherGuy->pParent->addHitStop(hitStopTarget+1);
                }
            }
            pOtherGuy->addHitStop(hitStopTarget+1);
#ifdef __EMSCRIPTEN__
            // only vibrate here in realtime mode
            if (pGuy->pSim == &defaultSim) {
                emscripten_vibrate(hitStopTarget*2);            
            }
#endif
        }
    }

    for (Guy *pGuy : attackers) {
        if (pGuy->grabbedThisFrame && pGuy->nextAction == -1) {
            pGuy->DoBranchKey();
            if (pGuy->nextAction != -1) {
                // only transition
                pGuy->AdvanceFrame(false);
                // only run keys, force position reset as this is a new hit
                if (pGuy->pOpponent) {
                    pGuy->pOpponent->locked = false;
                }
                pGuy->RunFrame(false);
                pGuy->WorldPhysics();
            } else {
                otherGuyLog(pGuy, true, "instagrab branch not found!");
            }
        }
    }

    for (auto &guy : clampGuys) {
        if (guy->deferredFocusCost) {
            if (guy->deferredFocusCost < 0) {
                guy->deferredFocusCost *= -1;
            }

            guy->setFocus(guy->focus - guy->deferredFocusCost);
            //log(logResources, "focus " + std::to_string(deferredFocusCost) + ", total " + std::to_string(focus));
            guy->deferredFocusCost = 0;
            if (!guy->parrying || !guy->successfulParry) {
                if (!guy->setFocusRegenCooldown(guy->parrying?240:120)) {
                    guy->focusRegenCooldown--;
                }
                guy->focusRegenCooldownFrozen = true;
            }
            //log(logResources, "regen cooldown " + std::to_string(focusRegenCooldown) + " (deferred spend, frozen)");
        }
        // clamp once everything is done, in case of trade
        guy->setFocus(guy->focus);
        guy->setGauge(guy->gauge);
    }

    // do unique interactions now
    std::unordered_set<Guy*> pitchers;
    std::unordered_set<Guy*> catchers;

    for (Guy *guy : pSim->everyone) {
        std::vector<UniqueBox> uniqueBoxes;
        guy->getUniqueBoxes(&uniqueBoxes);
        for (UniqueBox &box : uniqueBoxes) {
            if (box.uniquePitcher) {
                pitchers.insert(guy);
            } else {
                catchers.insert(guy);
            }
        }
    }

    for (Guy *pitcher : pitchers) {
        for (Guy *catcher : catchers) {
            std::vector<UniqueBox> uniqueBoxesPitcher;
            pitcher->getUniqueBoxes(&uniqueBoxesPitcher);
            std::vector<UniqueBox> uniqueBoxesCatcher;
            catcher->getUniqueBoxes(&uniqueBoxesCatcher);

            for (UniqueBox &pitcherBox : uniqueBoxesPitcher) {
                if (!pitcherBox.uniquePitcher) {
                    continue;
                }
                for (UniqueBox &catcherBox : uniqueBoxesCatcher) {
                    if (catcherBox.uniquePitcher) {
                        continue;
                    }
                    if (!(pitcherBox.checkMask & catcherBox.checkMask)) {
                        continue;
                    }
                    if (pitcher == catcher) {
                        continue;
                    }
                    if (doBoxesHit(pitcherBox.box, catcherBox.box)) {
                        if (!(pitcher->uniqueOpsAppliedMask & 1) || !(catcher->uniqueOpsAppliedMask & 2)) {
                            catcher->ApplyUniqueBoxOps(pitcherBox, pitcher);
                            pitcher->ApplyUniqueBoxOps(catcherBox, catcher);

                            // allow one pitch and one catch in either direction
                            // this seems to work until we find that you can catch from two different pitchers
                            pitcher->uniqueOpsAppliedMask |= 1;
                            catcher->uniqueOpsAppliedMask |= 2;
                        }
                    }
                }
            }
        }
    }
}

void Guy::ApplyUniqueBoxOps(UniqueBox &box, Guy *src)
{
    Guy *pGuyUniqueParamOp = box.holderIsTarget ? this : src;
    for (UniqueBoxOp &op : *box.pOps) {
        if (op.op == 1) {
            if (op.opParam0) {
                if (op.opParam1 == 0) {
                    pGuyUniqueParamOp->uniqueParam[op.opParam0-1] = op.opParam2;
                } else if (op.opParam1 == 1) { 
                    pGuyUniqueParamOp->uniqueParam[op.opParam0-1] += op.opParam2;
                }
            }
        } else if (op.op == 2) {
            pGuyUniqueParamOp->velocityX.data += op.opParam0;
            pGuyUniqueParamOp->velocityY.data += op.opParam1;
            pGuyUniqueParamOp->accelX.data += op.opParam2;
            pGuyUniqueParamOp->accelY.data += op.opParam3;
        } else if (op.op == 3) {
            // inertia?
            //pGuyUniqueParamOp->cancelInheritVelX.data = op.opParam0;
        } else if (op.op == 8) {
            pGuyUniqueParamOp->DoInstantAction(op.opParam4);
        } else if (op.op != 0 && op.op != 9) { // nop and.. hitmarker?
            log(logUnknowns, "unknown unique op " + std::to_string(op.op));
        }
    }
}

void Guy::ApplyHitEffectOnResources(HitEntry *pHitEffect, Guy *attacker, bool applyHit, bool isGrab)
{
    int dmgValue = pHitEffect->dmgValue;
    int attr1 = pHitEffect->attr1;

    if (isGrab) {
        dmgValue = 0;
    }
    if (applyHit && (comboHits == 0 || comboDamage == 0)) {
        // instant scale never applies to the move that starts the combo
        Guy *pMaybeParent = attacker->pParent ? attacker->pParent.pGuy : attacker;
        if (pMaybeParent->scalingTriggerID == attacker->scalingTriggerID) {
            pMaybeParent->triggerInstantScale = 0;
            pMaybeParent->actionInstantScale = 0;
        }
        for (Guy *pAttackerMinionOrSibling : pMaybeParent->getMinions()) {
            if (pAttackerMinionOrSibling->scalingTriggerID == attacker->scalingTriggerID) {
                pAttackerMinionOrSibling->triggerInstantScale = 0;
                pAttackerMinionOrSibling->actionInstantScale = 0;
            }
        }
    }
    int attackerInstantScale = attacker->triggerInstantScale + attacker->actionInstantScale;

    if (applyHit && (dmgValue || pHitEffect->recoverableDamage || attacker->pendingUnlockHit)) {
        if ((comboHits == 0 || comboDamage == 0)) {
            currentScaling = wallSplatScaling ? 80 : 100;
            pendingScaling = 0;
        }

        bool applyScaling = !attacker->appliedScaling;

        if (pendingScaling && applyScaling) {
            currentScaling -= pendingScaling;
            log(logHits, "applied " + std::to_string(pendingScaling) + " pending scaling current" + std::to_string(currentScaling));
            pendingScaling = 0;
        }

        if (applyScaling) {
            if (comboHits == 0 && !wallSplatScaling) {
                pendingScaling = attacker->pCurrentAction ? attacker->pCurrentAction->startScale : 0;
                if (pendingScaling < 0) {
                    weirdThirdHitPendingScaling = -pendingScaling;
                    pendingScaling = 0;
                }
                pendingScaling += attackerInstantScale;
            } else {
                pendingScaling = attacker->pCurrentAction ? attacker->pCurrentAction->comboScale : 10;
                pendingScaling += attackerInstantScale;
                if (currentScaling == 100) {
                    pendingScaling += 10;
                    if (weirdThirdHitPendingScaling) {
                        pendingScaling += weirdThirdHitPendingScaling;
                        weirdThirdHitPendingScaling = 0;
                    }
                }
            }
            log(logHits, "queued " + std::to_string(pendingScaling) + " pending scaling")
        }

        Guy *pResourceGuy = attacker->pParent ? attacker->pParent.pGuy : attacker;
        if (pResourceGuy->triggerSuperGainScaling < superGainScaling) {
            superGainScaling = pResourceGuy->triggerSuperGainScaling;
        }
        for (Guy *pResourceMinion : pResourceGuy->getMinions()) {
            if (pResourceMinion->triggerSuperGainScaling < superGainScaling) {
                superGainScaling = pResourceMinion->triggerSuperGainScaling;
            }
        }

        if (attacker->scalingTriggerID != lastScalingTriggerID && !applyScaling) {
            // the combo has moved past that attack, so the instant scale is baked in
            attackerInstantScale = 0;
        }
        attacker->appliedScaling = true;
        wallSplatScaling = false;
        if (applyScaling) {
            lastScalingTriggerID = attacker->scalingTriggerID;
        }
        if (attacker->isProjectile && attacker->pParent) {
            if (attacker->pParent->scalingTriggerID == attacker->scalingTriggerID) {
                attacker->pParent->appliedScaling = true;
            }
            for (Guy *pAttackerSibling : attacker->pParent->getMinions()) {
                if (pAttackerSibling->scalingTriggerID == attacker->scalingTriggerID) {
                    pAttackerSibling->appliedScaling = true;
                }
            }
        }
        for (Guy *pAttackerMinion : attacker->getMinions()) {
            if (pAttackerMinion->scalingTriggerID == attacker->scalingTriggerID) {
                pAttackerMinion->appliedScaling = true;
            }
        }
    }

    int effectiveScaling = currentScaling - attackerInstantScale;

    if (effectiveScaling < 10) {
        effectiveScaling = 10;
    }

    StyleData &attackerStyleData = attacker->pCharData->styles[attacker->styleInstall];
    effectiveScaling = effectiveScaling * attackerStyleData.attackScale / 100;

    if (driveScaling) {
        effectiveScaling = effectiveScaling * 85 / 100;
    }
    if (perfectScaling) {
        effectiveScaling = effectiveScaling * 50 / 100;
    }
    if (wallSlamScaling) {
        effectiveScaling = effectiveScaling * 80 / 100;
    }

    if (attacker->superAction) {
        if (attacker->superLevel == 1 && effectiveScaling < 30) {
            effectiveScaling = 30;
        }
        if (attacker->superLevel == 2 && effectiveScaling < 40) {
            effectiveScaling = 40;
        }
        if (attacker->superLevel == 3 && effectiveScaling < 50) {
            effectiveScaling = 50;
        }
    }

    if (blocking) {
        effectiveScaling = 100;
    }

    int moveDamage = dmgValue * effectiveScaling / 100;
    int prevHealth = health;
    health -= moveDamage;
    if (alreadyDeadButDoesNotKnow && !(attr1 & (1<<4))) {
        health = 0;
    }
    if (moveDamage && (!blocking || !parrying)) {
        recoverableHealth = 0;
    }
    log(logHits, "effective scaling " + std::to_string(effectiveScaling) + " " + std::to_string(moveDamage) + " attacker scalingTriggerID " + std::to_string(attacker->scalingTriggerID));

    if (pHitEffect->recoverableDamage) {
        int recoverableDamage = pHitEffect->recoverableDamage * effectiveScaling / 100;
        health -= recoverableDamage;
        comboDamage += recoverableDamage;
        recoverableHealth += recoverableDamage;
        recoverableHealthCooldown = 120;

        if (health <= 0) {
            recoverableHealth -= -health + 1;
            if (recoverableHealth >= 0) {
                health = 1;
            } else {
                recoverableHealth = 0;
                recoverableHealthCooldown = 0;
                health = 0;
            }
        }
    }

    if (health <= 0) {
        if (prevHealth && attr1 & (1<<4)) {
            health = 1;
            alreadyDeadButDoesNotKnow = true;
        } else {
            health = 0;
        }
    }

    // todo if health 0 mark finish here?

    if (moveDamage > 0 || pHitEffect->recoverableDamage > 0 || isGrab) {
        // look for minions to delete on damage
        for (auto &minion: getMinions()) {
            if (minion->isProjectile && minion->pCurrentAction->pProjectileData && minion->pCurrentAction->pProjectileData->flags & (1<<6)) {
                minion->die = true;
            }
        }
        if (pOpponent && pOpponent->debuffTimer) {
            pOpponent->debuffTimer = 1;
        }
    }

    if (moveDamage > 0) {
        comboDamage += moveDamage;
        lastDamageScale = effectiveScaling;

        DoInstantAction(582); // IMM_DAMAGE_INIT (_init? is there another?)

        if (styleInstall >= 0 && (size_t)styleInstall < pCharData->styles.size()) {
            StyleData &style = pCharData->styles[styleInstall];
            if (style.terminateState & (1ULL<<32)) {
                RevokeStyle();
            }
        }
    }

    Guy *pResourceGuy = attacker;
    if (attacker->isProjectile) {
        pResourceGuy = attacker->pParent;
    }

    int scaledFocusGain = pHitEffect->focusGainTarget;
    if (!parrying && (!burnout || scaledFocusGain > 0)) {
        if (perfectScaling && scaledFocusGain < 0) {
            scaledFocusGain = scaledFocusGain * 50 / 100;
        }
        focus += scaledFocusGain;
        if (pResourceGuy->uniqueID == 0) {
            pSim->comboProbe.focusDmg += -scaledFocusGain;
        }
        log(logResources, "focus " + std::to_string(scaledFocusGain) + " (hit), total " + std::to_string(focus));
        if (scaledFocusGain < 0 && !superFreeze) {
            // todo apparently start of hitstun except if super where it's after??
            if (!setFocusRegenCooldown(91) && !focusRegenCooldownFrozen) {
                focusRegenCooldown++; // it freezes for one frame but doesn't apply
            }
            log(logResources, "regen cooldown " + std::to_string(focusRegenCooldown) + " (hit)");
        }

    }
    int scaledSuperGain = pHitEffect->superGainTarget;
    if (perfectScaling) {
        scaledSuperGain = scaledSuperGain * 80 / 100;
    }
    scaledSuperGain = scaledSuperGain * pCharData->styles[styleInstall].gaugeGainRatio / 100;
    gauge += scaledSuperGain;

    // set resources directly, will be clamped by caller, for trades
    if (!pResourceGuy->driveRushCancel && !driveScaling) {
        scaledFocusGain = pHitEffect->focusGainOwn;
        if (perfectScaling) {
            scaledFocusGain = scaledFocusGain * 50 / 100;
        }
        pResourceGuy->focus += scaledFocusGain;
        if (pResourceGuy->uniqueID == 0) {
            pSim->comboProbe.focusGain += scaledFocusGain;
        }
    }
    StyleData &style = pResourceGuy->pCharData->styles[pResourceGuy->styleInstall];
    scaledSuperGain = pHitEffect->superGainOwn * style.gaugeGainRatio / 100;
    if (perfectScaling) {
        scaledSuperGain = scaledSuperGain * 80 / 100;
    }
    scaledSuperGain = scaledSuperGain * superGainScaling / 100;
    pResourceGuy->gauge += scaledSuperGain;
    if (pResourceGuy->uniqueID == 0) {
        pSim->comboProbe.gaugeGain += scaledSuperGain;
    }
}

void Guy::ApplyHitEffect(HitEntry *pHitEffect, Guy *attacker, bool applyHit, bool isGrab, bool isDrive, bool isDomain, bool isTrade, bool isClash, HurtBox *pHurtBox)
{
    int comboAdd = pHitEffect->comboAdd;
    int juggleFirst = pHitEffect->juggleFirst;
    int juggleAdd = pHitEffect->juggleAdd;
    int hitEntryHitStun = pHitEffect->hitStun;
    int destX = pHitEffect->moveDestX;
    int destY = pHitEffect->moveDestY;
    int destTime = pHitEffect->moveTime;
    int dmgType = pHitEffect->dmgType;
    int moveType = pHitEffect->moveType;
    int floorTime = pHitEffect->floorTime;
    int downTime = pHitEffect->downTime;
    bool jimenBound = pHitEffect->jimenBound;
    bool kabeBound = pHitEffect->kabeBound;
    bool kabeTataki = pHitEffect->kabeTataki;
    int attackStrength = pHitEffect->dmgPower;
    int attr0 = pHitEffect->attr0;
    int attr1 = pHitEffect->attr1;
    int attr2 = pHitEffect->attr2;
    int attr3 = pHitEffect->attr3;
    int ext0 = pHitEffect->ext0;

    int dmgKind = pHitEffect->dmgKind;
    // int dmgPart = (*pHitEffect)["DmgPart"];
    // int dmgVari = (*pHitEffect)["DmgVari"];
    // int curveTargetID = hitEntry["CurveTgtID"];

    if (downTime == 0 && dmgType != 22) {
        downTime = 30;
    }

    if (isDrive) {
        juggleAdd = 0;
        juggleFirst = 0;
    }

    if (!hitStun) {
        // in case the previous 'combo start' was an armor hit or something
        comboHits = 0;
    }

    noCounterPush = attr0 & (1<<0);
    bool piyoBound = attr1 & (1<<2);
    noBackRecovery = attr1 & (1<<6);
    bool useParentDirection = attr1 & (1<<10);
    bool usePositionAsDirection = attr1 & (1<<11);
    recoverForward = attr3 & (1<<0);
    recoverReverse = attr3 & (1<<1);
    frontDamage = attr3 & (1<<2);
    backDamage = attr3 & (1<<3);

    if (comboAdd && (applyHit || isGrab)) {
        setAttacker(attacker);
    }

    Guy *attackerForDirection = attacker;
    if (useParentDirection && attacker->pParent) {
        attackerForDirection = attacker->pParent;
    }

    bool doSwitchDirection = applyHit && !isGrab && pHitEffect->throwRelease != 3;
    if (dmgType == 21 || dmgType == 22 || dmgType == 26) {
        doSwitchDirection = false; // grab type hits that happen even as unlock
        usePositionAsDirection = true;
    }

    Fixed attackerDirection = attackerForDirection->direction;
    if (attackerForDirection->innerDirection != attackerDirection && !attackerForDirection->pendingUnlockHit) {
        attackerDirection = attackerForDirection->innerDirection;
    }
    if (usePositionAsDirection) {
        if (attackerForDirection->needsTurnaround(Fixed(0), attackerDirection)) {
            attackerDirection *= Fixed(-1);
        }
    }
    Fixed hitVelDirection = attackerDirection * Fixed(-1);
    // in a real crossup, hitvel will go opposite the direction of the hit player
    if ((attackerForDirection->pendingUnlockHit || backDamage || frontDamage) && attackerForDirection->needsTurnaround(Fixed(10))) {
        attackerDirection *= Fixed(-1);
    }

    log(logHits, "recoverForward " + std::to_string(recoverForward) + " recoverReverse " + std::to_string(recoverReverse) +
                 " frontDamage " + std::to_string(frontDamage) + " backDamage " + std::to_string(backDamage));

    if (doSwitchDirection && (!recoverReverse || backDamage) && !isDomain && direction == attackerDirection) {
        // like in a sideswitch combo
        switchDirection();
        log(logHits, "hit switchDirection!");
    }
    if (doSwitchDirection && recoverReverse && direction != (attackerForDirection->pendingUnlockHit ? attackerForDirection->direction : attackerForDirection->innerDirection)) {
        log(logHits, "reverse facing hit switchDirection!");
        switchDirection();
    }

    // if (doSwitchDirection && attackerForDirection->pendingUnlockHit && recoverReverse && !needsTurnaround()) {
    //     log(logHits, "unlock switchDirection!");
    //     switchDirection();
    //     hitVelDirection *= Fixed(-1);
    // }
    // if (doSwitchDirection && recoverReverse && !isDomain && direction != attackerDirection) {
    //     // like in a sideswitch combo
    //     switchDirection();
    //     log(logHits, "hit reverse switchDirection!");
    // }
    // like guile 4HK has destY but stays grounded if hits grounded
    if (!(dmgType & 8) && !(dmgType == 21) && !(dmgType == 32) && !airborne) {
        destY = 0;
    }

    // some scripts will go into high hitbox + landingadjust to be immediately airborne no matter what
    bool willBeAirborne = moveType == 13;

    if (destY < 0 && !getAirborne() && !willBeAirborne) {
        destY = 0;
    }

    if (!getAirborne() && !locked && destY == 0) {
        posY = Fixed(0);
        posOffsetY = Fixed(0);
        velocityY = Fixed(0);
        accelY = Fixed(0);
        airborne = false;
    }

    if (blocking || isClash) {
        // todo should we remove other special status here?
        destY = 0;
        // don't get poisoned or otherwise debuffed when blocking
        if (applyHit) { // lame way to let direct damage through even if blocking
            dmgKind = 0;
        }
    }

    // if going airborne, start counting juggle
    bool startingJuggle = (!airborne && destY != 0) || ((airborne || isDomain || attacker->pendingUnlockHit) && comboHits == 0);
    if (applyHit && startingJuggle) {
        juggleCounter = juggleFirst;
    } else if (applyHit && (airborne || isDomain || attacker->pendingUnlockHit)) {
        juggleCounter += juggleAdd;
    }

    if (juggleCounter < 0) {
        juggleCounter = 0;
    }

    if (isDrive) {
        hitEntryHitStun += 4;
    }

    bool forceStand = false;

    if (applyHit) {
        resetHitStunOnLand = false;
        resetHitStunOnTransition = false;
        knockDown = false;
        knockDownFrames = 3;

        if (moveType == 1) {
            crouching = false;
            forceStand = true;
        }
    }
    if (downTime <= 1) {
        downTime = 3;
    }
    if (applyHit && !isGrab) {
        if (destY != 0 && !isDomain)
        {
            // this is set on honda airborne hands
            // juggle state, just add a bunch of hitstun
            hitEntryHitStun += 500000;
            resetHitStunOnLand = true;

            knockDownFrames = downTime;

            if (forceKnockDownState || dmgType == 11 || dmgType == 15 || isDrive) {
                if (dmgType == 11) {
                    // don't add the force knockdown hitstop later, ours is built-in and supercedes i guess
                    // todo also 15 and drive or??
                    forceKnockDownState = false;
                }
                knockDown = true;
                // slide velocity while on the ground?
                groundSlideVelX = Fixed(-pHitEffect->boundDest) / Fixed(downTime);
            } else {
                knockDown = false;
                groundSlideVelX = Fixed(0);
            }
        }

        if (moveType == 11 || moveType == 10 || moveType == 18 || moveType == 74) { // crumples, hkds
            if (destY == 0) {
                hitEntryHitStun += 500000;
                resetHitStunOnTransition = true;
            }
            knockDown = true;
            knockDownFrames = downTime;
            kabeTataki = false;
        }
    }

    bool appliedAction = false;

    if (applyHit && !isGrab) {
        if (dmgType == 13) {
            knockDown = true;
            if (jimenBound && floorTime) {
                groundSlideVelX = Fixed(-pHitEffect->boundDest) / Fixed(downTime);
            }
            bool doKnockDown = destY == 0 && (pHitEffect->throwRelease == 1 || hitEntryHitStun == 0) && !jimenBound; // ?
            // if (moveType == 15 && destTime != 0) {
            //     doKnockDown = false; // this overrides that, looks like
            // }
            if (!isDomain && applyHit && ((piyoBound && destY == 0) || doKnockDown)) { // ??
                knockDownFrames = 0;
                hitEntryHitStun = downTime;
                resetHitStunOnLand = false;
                resetHitStunOnTransition = false;
                nextAction = backDamage ? 331 : 330;
                knockDownFrameCounter = pSim->frameCounter;
                appliedAction = true;
                isDown = true;
                if (pHitEffect->throwRelease == 3) {
                    velocityX = Fixed(0);
                    accelX = Fixed(0);
                }
            } else {
                knockDownFrames = downTime;
            }

            //resetHitStunOnTransition = true;
        }

        // if (jimenBound && !pHitEffect->floorDestY) {
        //     jimenBound = false;
        //     // it stays on the ground one more frame in lieu of a ground bounce?
        //     knockDownFrames += 1;
        // }

        if (dmgType == 30 && blocking) {
            kabeTataki = false;
        }

        if (dmgType == 31) {
            kabeTataki = true;
        }

        if (dmgType == 27) {
            kabeTataki = true;
            stunSplat = true;
        }

        if (attr0 & (1<<9) && comboHits) {
            kabeBound = false;
            kabeTataki = false;
        }

        if (parrying) {
            kabeTataki = false;
        }

        // you don't seem to be able to ground bounce if true grounded, unless it's an unlock?
        if (jimenBound && !getAirborne() && !attacker->pendingUnlockHit && !willBeAirborne && destY <= 0) {
            jimenBound = false;
        }
    }

    if (applyHit) {
        if (!blocking) {
            beenHitThisFrame = true;
            comboHits += comboAdd;
        }
        wasHit = true;

        if (pHitEffect->invicibilityTime > 0) {
            strikeProtectionFrames = pHitEffect->invicibilityTime;
        }
    }

    bool appliedHitStun = false;

    if (!isDomain && (applyHit || isClash)) {
        // not sure if the right check to reset hitstun to 0 only in some cases
        // maybe time to start adding lots of hitstun as a juggle state
        if (hitEntryHitStun > 0 || dmgType == 21 || dmgType == 22) {
            hitStun = hitEntryHitStun;
            appliedHitStun = true;
        }
    }

    //int origPoseStatus = getPoseStatus() - 1;

    if (isGrab) {
        grabAdjust = !(attr2 & (1<<5));
        if (moveType == 0) {
            destX = 0;
            destY = 0;
        }
    }

    if (applyHit || isClash) {
        if (destY > 0 && !isDomain) {
            airborne = true;
            // todo this might be too late if they had knockdown state on.. we can delay extra landing transition if so
            landed = false;
        }

        // special ground status, ground bounce OR tumble OR slide
        groundBounce = false;
        tumble = false;
        tumbleFrames = 0;
        slide = false;

        // special wall status, splat OR bounce (NOT exclusive from special gronud satatus)
        wallSplat = false;
        wallBounce = false;
        wallSplatScaling = false;

        wallStopped = false;
        wallStopFrames = false;

        if (!isDomain && !isGrab && !isClash) {
            if (jimenBound && !floorTime && !getAirborne() && dmgType != 21) {
                nextAction = 350;
                appliedAction = true;
                hitStun = 2;
                knockDownFrames = downTime;
            } else
            if (jimenBound && floorTime) {
                int floorDestX = pHitEffect->floorDestX;
                int floorDestY = pHitEffect->floorDestY;

                if (backDamage) {
                    floorDestX *= -1;
                }

                groundBounce = true;
                groundBounceVelX = Fixed(-floorDestX) / Fixed(floorTime);
                groundBounceAccelX = Fixed(floorDestX) / Fixed(floorTime * 32);
                //log(logHits, "floorDestX" + std::to_string(floorDestX) + " floorTime" + std::to_string(floorTime));
                if (direction == Fixed(-1) && groundBounceAccelX.data & 63) {
                    // ??
                    groundBounceAccelX.data += 1;
                }
                groundBounceVelX -= groundBounceAccelX;

                groundBounceVelY = Fixed(floorDestY * 4) / Fixed(floorTime);
                groundBounceAccelY = fixDivWithBias(Fixed(floorDestY * -8) , Fixed(floorTime * floorTime));
                groundBounceVelY -= groundBounceAccelY;
            } else {
                if (moveType == 69) {
                    knockDown = true;
                    tumble = true;
                    tumbleFrames = 1;
                    // todo move this into some kind of 'next vel' and debloat the guy struct
                    groundSlideVelX = Fixed(-pHitEffect->boundDest) / Fixed(downTime - 27); // TWENTY-SEVEN
                    knockDownFrames = downTime - 27;
                }
                if (moveType == 9 || moveType == 19) {
                    int boundDest = pHitEffect->boundDest;
                    if (backDamage) {
                        boundDest *= -1;
                    }

                    groundBounceVelX = Fixed(-boundDest * 2) / Fixed(28);
                    groundBounceAccelX = fixDivWithBias(Fixed(boundDest * 2), Fixed(28 * 28));

                    if (moveType == 9) {
                        // grounded transition
                        nextAction = 332;
                        appliedAction = true;
                        knockDownFrames = 38;
                        afterSlideKnockDownFrames = downTime;
                    } else {
                        knockDown = true;
                        slide = true;
                        knockDownFrames = 37;
                        afterSlideKnockDownFrames = downTime;
                    }
                }
            }

            int wallTime = pHitEffect->wallTime;
            if (kabeTataki) {
                // this can happen even if you block! blocked DI
                wallSplat = true;
                splatKnockDownFrames = downTime;
                if (tumble) {
                    splatKnockDownFrames += 1;
                }
                wallSplatScaling = true;
                wallStopFrames = pHitEffect->wallStop + 2;
                if (stunSplat) {
                    wallStopFrames = 0;
                }
            } else if (kabeBound && wallTime) {
                int wallDestX = pHitEffect->wallDestX;
                int wallDestY = pHitEffect->wallDestY;
                wallStopFrames = pHitEffect->wallStop + 2;

                wallBounce = true;
                wallBounceVelX = fixDivWithBias(Fixed(-wallDestX) , Fixed(wallTime));
                wallBounceVelY = Fixed(wallDestY * 4) / Fixed(wallTime);
                wallBounceAccelY = fixDivWithBias(Fixed(wallDestY * -8) , Fixed(wallTime * wallTime));
                wallBounceVelY -= wallBounceAccelY;
            }
        }

        //if (destTime != 0)
        {
            if ((dmgType == 21 || dmgType == 22) && attacker->pendingUnlockHit) {
                // thrown? constant velocity one frame from now, ignore place/hitvel, hard knockdown after hitstun is done
                if (!locked) {
                    log(logErrors, "nage but not locked?");
                }
                if (dmgType == 21 && destTime != 0) {
                    // those aren't actually used but they're set in game so it quiets some warnings
                    // there's a race condition with getting them right, because the hit is applied
                    // from RunFrame -> lockkey, and the velocity will be off by one frame depending
                    // on who's RunFrame runs first
                    int factor = destTime == 1 ? -1 : -2;
                    hitVelX = Fixed(hitVelDirection.i() * destX * factor) / Fixed(destTime);
                    hitAccelX = fixDivWithBias(Fixed(hitVelDirection.i() * destX * 2) , Fixed(destTime * destTime));

                    velocityX = Fixed(destX) / Fixed(destTime);
                }

                nageKnockdown = true;
                knockDown = true;
                knockDownFrames = dmgType == 22 ? pHitEffect->downTime : downTime;
                if (knockDownFrames < 1) {
                    knockDownFrames = 1;
                }
                // the bounddest for this is always positive
                if (!groundBounce) {
                    groundSlideVelX = Fixed(direction.i() * -1 * hitVelDirection.i() * pHitEffect->boundDest) / Fixed(std::min(downTime, 15));
                }

                // maybe we need to actually let the ground bounce through here
                if (jimenBound && !floorTime && !getAirborne()) {
                    knockDownFrames += 1;
                }

                // commit current place offset
                posX = posX + (posOffsetX * direction);
                posOffsetX = Fixed(0);
                bgOffsetX = Fixed(0);

                if (hitStun > 1) {
                    hitStun--;
                }

                bool noHitPush = pHitEffect->throwRelease == 1 && (backDamage || (destX == 0 && destY == 0));
                bool noThrowTravel = pHitEffect->throwRelease == 1 && destY == 0 && !getAirborne();

                if (hitStun == 0 || piyoBound || (throwRelease == 0 && destY == 0) || noThrowTravel) {
                    hitStun = 1; // so AdvanceFrame knocks us down
                }

                if (dmgType == 22 && hitStun == 1) {
                    AdvanceFrame(false);
                    log(logHits, "advanced after nage unlock?");
                    appliedAction = true;
                }

                if ((noHitPush || (noThrowTravel && destTime > 1)) && dmgType == 21) {
                    hitVelX = Fixed(0);
                    hitAccelX = Fixed(0);
                    if (noHitPush && noThrowTravel && groundSlideVelX == Fixed(0)) {
                        // it stays for this frame then goes into knockdown
                        // we won't runframe again at this vel so do it by hand
                        posX += velocityX * direction;
                        // todo should probably turnaround here under certain conditions maybe
                    }
                }

                if (destY != 0) {
                    if (destY > 0) {
                        velocityY = Fixed(destY * 4) / Fixed(destTime);
                        accelY = fixDivWithBias(Fixed(destY * -8) , Fixed(destTime * destTime));
                        velocityY -= accelY;
                    } else {
                        velocityY = Fixed(destY) / Fixed(destTime);
                        accelY = Fixed(0);
                    }
                }
            } else if (!isDomain && destTime != 0 && moveType != 9) {
                // generic pushback/airborne knock
                if (!airborne) {
                    if (parrying) {
                        destX = destX / 2;
                    }
                    int factor = destTime == 1 ? -1 : -2;
                    hitVelX = Fixed(hitVelDirection.i() * destX * factor) / Fixed(destTime);
                    if (destX < 0 && hitVelX.data & 63) {
                        hitVelX.data -= 1;
                    }
                    hitAccelX = Fixed(hitVelDirection.i() * destX * 2) / Fixed(destTime * destTime);
                    if (hitAccelX < 0 && hitAccelX.data & 127 && destX > 0) {
                        hitAccelX.data -= 1;
                    } else if (hitAccelX > 0 && hitAccelX.data & 127 && destX > 0) {
                        hitAccelX.data += 1;
                    }
                    if (moveType == 18) {
                        hitVelX = Fixed(0);
                        hitAccelX = Fixed(0);
                    }
                    velocityX = Fixed(0);
                    accelX = Fixed(0);
                } else {
                    hitVelX = Fixed(0);
                    hitAccelX = Fixed(0);
                    velocityX = Fixed(-destX) / Fixed(destTime);
                    // todo not just on unlock?
                    if (recoverReverse) {
                        velocityX *= Fixed(-1);
                    }
                    if (destX < 0 && velocityX.data & 63) {
                        // this bias not like the others?
                        velocityX.data += 1;
                    }
                    accelX = Fixed(0);
                }

                if (destY != 0) {
                    if (destY > 0) {
                        velocityY = Fixed(destY * 4) / Fixed(destTime);
                        accelY = fixDivWithBias(Fixed(destY * -8) , Fixed(destTime * destTime));
                        velocityY -= accelY;
                    } else {
                        velocityY = fixDivWithBias(Fixed(destY) , Fixed(destTime));
                        accelY = Fixed(0);
                    }
                }
            }
        }
    }

    if (dmgType == 11 && attacker->pendingUnlockHit && destTime != 0) {
        int factor = destTime == 1 ? -1 : -2;
        hitVelX = Fixed(hitVelDirection.i() * destX * factor) / Fixed(destTime);
        hitAccelX = fixDivWithBias(Fixed(hitVelDirection.i() * destX * 2) , Fixed(destTime * destTime));
        nageKnockdown = true;
    }

    if (!isDomain && applyHit && !appliedAction && !isGrab) {
        int prevNextAction = nextAction;
        if (blocking) {
            if (parrying) {
                nextAction = 483; // todo script depends on attack height?
                if (attacker->hasBeenPerfectParriedThisFrame) {
                    nextAction = 486;
                    hitStun = 1;
                    hitVelX = Fixed(0);
                    hitAccelX = Fixed(0);
                }
            } else {
                nextAction = 160 + attackStrength;
                if (currentInput & DOWN) {
                    nextAction = 174 + attackStrength;
                }
            }
        } else {
            //if (dmgType & 3) { // crumple? :/

            // haven't found a situation where dm_info_tbl helped as-is yet
            // bool foundAirborne = false;
            // std::string moveTypeString = to_string_leading_zeroes(moveType, 2);
            // if (staticPlayer["dm_info_tbl"].contains(moveTypeString)) {
            //     nlohmann::json &dmEntryJson = staticPlayer["dm_info_tbl"][moveTypeString];
            //     int dmType = dmEntryJson["type"];
            //     int dmPose = dmEntryJson["pose"];
            //     int dmActID = dmEntryJson["actID"];
            //     if (dmActID != -1 && dmType == dmgType && (dmPose == 255 || dmPose == origPoseStatus)) {
            //         if (dmPose == 2) foundAirborne = true;
            //         nextAction = dmActID;
            //     }

            if (moveType == 75) {
                nextAction = 296;
            } else if (moveType == 74) {
                nextAction = 258;
            } else if (moveType == 72) {
                if (attackStrength >= 2) {
                    nextAction = 268;
                } else {
                    nextAction = 267;
                }
            } else if (moveType == 71) {
                if (attackStrength >= 2) {
                    nextAction = 262;
                } else {
                    nextAction = 261;
                }
                if (!forceStand && (crouching || getCrouching())) {
                    nextAction += 3;
                    crouching = true;
                }
            } else if (moveType == 18) {
                nextAction = 274;
            } else if (moveType == 15) {
                if (pHitEffect->throwRelease != 3) {
                    nextAction = noBackRecovery ? 339 : 338;
                }
            } else if (moveType == 13) { // set on wall bounce
                nextAction = 232;
            } else if (moveType == 11) {
                nextAction = 277; // back crumple?
            } else if (moveType == 10) {
                nextAction = 276;
            } else if (moveType == 3) {
                // not a crumple, just a long stun
                nextAction = 279; // seen on guile 5hp, moveType 3
                //}
                // if (airborne) {
                //     nextAction = 255;
                // }
            } else if (!locked || (attacker->pendingUnlockHit && dmgType == 3 && destY == 0)) {
                if (attacker->pendingUnlockHit) {
                    posX = posX + (posOffsetX * direction);
                    posOffsetX = Fixed(0);
                    bgOffsetX = Fixed(0);
                }
                if (pHurtBox && pHurtBox->flags & hurtBoxFlags::head) {
                    nextAction = 200 + attackStrength;
                } else if (pHurtBox && pHurtBox->flags & hurtBoxFlags::legs) {
                    nextAction = 208 + attackStrength;
                } else {
                    nextAction = 204 + attackStrength;
                }
                if ( !forceStand && (crouching || getCrouching())) {
                    nextAction = 212 + attackStrength;
                }
            }

            if (getAirborne() || posY > Fixed(0) || destY > 0) {
                // those specific scripts apply even for airborne/launch
                if (moveType == 22) {
                    nextAction = 232;
                } else if (moveType == 17) {
                    nextAction = 282;
                } else if (moveType == 16) {
                    nextAction = 280;
                } else if (moveType == 15) {
                    if (destTime != 0) {
                        nextAction = backDamage ? 351 : 350;
                    }
                    if (destY < 0 && getAirborne() && currentAction != 350 && currentAction != 351) {
                        nextAction = 241;
                    }
                } else if (moveType == 12 && !knockDown) {
                    nextAction = 222;
                } else if (!locked || (attacker->pendingUnlockHit && moveType == 69)) {
                    // generic angle-based launch
                    float angle = std::fmod(std::atan2(destY,destX)/std::numbers::pi*180.0,360);
                    //log(logHits, "launch angle " + std::to_string(angle));

                    if (angle >= 57.5) {
                        nextAction = 251; // 90
                    } else if (angle >= 22.5) {
                        nextAction = 252; // 45
                    } else if (angle >= -22.5) {
                        nextAction = 253; // 00
                    } else if (angle >= -57.5) {
                        nextAction = 254; // -45
                    } else {
                        nextAction = 255; // -90
                    }

                    if (ext0 != 0) {
                        nextAction = 250 + ext0; // weird override ??
                    }
                }
            }
        }

        if (prevNextAction != nextAction) {
            appliedAction = true;
        }
    }

    if (appliedAction) {
        NextAction(false, false);
        WorldPhysics(true);

        // if you get hit out of an od move?
        if (focusRegenCooldownFrozen) {
            focusRegenCooldownFrozen = false;
            if (focusRegenCooldown) {
                focusRegenCooldown++;
            }
            log(logResources, "regen cooldown unfrozen (hit out of freeze move)");
        }

        if (appliedHitStun && hitStun) {
            actionInitialFrame = pHitEffect->curveTargetID;
            if (isTrade) {
                actionInitialFrame = 1; // ????
            }
            while (actionInitialFrame > 3) {
                actionInitialFrame -= 3; // everyone knows you do that
            }
            if (actionInitialFrame < 1) {
                actionInitialFrame = 1;
            }
            if (pHitEffect->curveTargetID == 10) {
                // is it just a table? ....
                actionInitialFrame = 3;
            }
            log(logTransitions, "action initial frame " + std::to_string(actionInitialFrame));
            int frameCount = hitStun - 2;
            if (resetHitStunOnTransition) {
                frameCount = pHitEffect->hitStun - 2;
            }
            if (resetHitStunOnLand) {
                frameCount = 0;
            }
            if (frameCount < 0) { 
                frameCount = 0;
            }
            if (frameCount == 0) {
                actionSpeed = Fixed(1);
            } else {
                actionSpeed = fixDivWithBias(Fixed(pCurrentAction->recoveryEndFrame - 1 - actionInitialFrame), Fixed(frameCount));
            }
        }
    }

    // if (jimenBound && !airborne) {
    //     AdvanceFrame(false);
    //     //posX += velocityX * direction;
    // }

    // if (attacker->pendingUnlockHit && floorTime) {
    //     noAccelNextFrame = true;
    //     noVelNextFrame = true;
    // }

    // fire/elec/psychopower effect
    // the two that seem to matter for gameplay are 9 for poison and 11 for mine
    if (dmgKind == 11) {
        // todo change hit marker color
        debuffTimer = 300;
    } else if (dmgKind == 9) {
        poisoned = true;
        debuffTimer = 420;
    }
}

bool Guy::CheckHitBoxCondition(int conditionFlag)
{
    if (conditionFlag == 0) {
        return true;
    }
    if (isProjectile && pParent) {
        return pParent->CheckHitBoxCondition(conditionFlag);
    }
    bool conditionMet = false;
    if ( conditionFlag & (1<<0) && hitThisMove) {
        conditionMet = true;
    }
    if ( conditionFlag & (1<<1) && hasBeenBlockedThisMove) {
        conditionMet = true;
    }
    if ( conditionFlag & (1<<2) &&
        (!hitThisMove && !hasBeenBlockedThisMove &&
        !hitAtemiThisMove && !hitArmorThisMove &&
        !hasBeenParriedThisMove && !hasBeenPerfectParriedThisMove)) {
        conditionMet = true;
    }
    if ( conditionFlag & (1<<3) && (hitCounterThisMove || hitPunishCounterThisMove)) {
        conditionMet = true;
    }
    if ( conditionFlag & (1<<4) && hasBeenParriedThisMove) {
        conditionMet = true;
    }
    if ( conditionFlag & (1<<5) && hitAtemiThisMove) {
        conditionMet = true;
    }
    if ( conditionFlag & (1<<6) && hitArmorThisMove) {
        conditionMet = true;
    }
    if ( conditionFlag & (1<<7) && hasBeenPerfectParriedThisMove) {
        conditionMet = true;
    }

    return conditionMet;
}

void Guy::DoBranchKey(bool preHit)
{
    int maxBranchType = -1;

    if (!pCurrentAction) {
        return;
    }

    for (auto& branchKey : pCurrentAction->branchKeys)
    {
        if (branchKey.startFrame > currentFrame || branchKey.endFrame <= currentFrame) {
            continue;
        }

        bool doBranch = false;
        bool branchInducedLanding = false;
        int branchType = branchKey.type;
        int64_t branchParam0 = branchKey.param00;
        int64_t branchParam1 = branchKey.param01;
        int64_t branchParam2 = branchKey.param02;
        int64_t branchParam3 = branchKey.param03;
        int64_t branchParam4 = branchKey.param04;
        int branchAction = branchKey.branchAction;
        int branchFrame = branchKey.branchFrame;
        bool keepFrame = branchKey.keepFrame;

        if (branchType <= maxBranchType) {
            // todo high priority field maybe overrides that?
            continue;
        }

        // ignore deferral here. weird
        if (hitStop && (branchType != 2 && branchType != 4)) {
            continue;
        }

        switch (branchType) {
            case 0: // always?
                doBranch = true;
                break;
            case 1:
                    // else.. we could have 'denied' the condition because prehit, so avoid those there
                    // it seems like a hack, maybe some else branches are meant to work prehit - if so,
                    // we'll need to keep more careful track of why we might have not taken a branch
                    if (deniedLastBranch && !preHit) {
                        doBranch = true;
                    }
                    break;
                case 2:
                    {
                        // is atemi/armor right or this this for guard branch below?
                        if (branchParam0) {
                            int match = hitIDsThisMove & branchParam0;
                            if (branchParam2 == 1 && match == branchParam0) {
                                doBranch = true;
                            } else if (branchParam2 == 0 && match != 0) {
                                doBranch = true;
                            }
                        } else {
                            if (hitThisMove) {
                                doBranch = true;
                            }
                        }
                        if (preHit) {
                            doBranch = false;
                        }
                    }
                    break;
                case 4:
                    if (!preHit && (hasBeenBlockedThisMove || hasBeenParriedThisMove || hitArmorThisMove)) {
                        doBranch = true;
                    }

                    break;
                case 5: // swing.. not hit?
                    if (!preHit) {
                        // todo there's also a param1 (jp 4hk)
                        if (branchParam0) {
                            if ((touchedIDsThisMove & branchParam0) == 0) {
                                doBranch = true;
                            }
                        } else if (!hitThisMove && !hasBeenBlockedThisMove && !hasBeenParriedThisMove && !hitArmorThisMove) {
                            doBranch = true;
                        }
                    }
                    break;
                case 11:
                    {
                        Guy *pGuy = pParent ? pParent.pGuy : this;
                        if (branchParam3 == 1 || branchParam3 == 2) {
                            pGuy = pOpponent;
                        }
                        if (pGuy == nullptr) {
                            log(logErrors, "that action branch not gonna work");
                        } else if (pGuy->currentAction == branchParam0 && (branchParam1 == -1 || pGuy->styleInstall == branchParam1)) {
                            doBranch = true;
                        }
                    }
                    break;
                case 12: // height
                    {
                        // param0 = whose height - 0 owner immediate, 1 target immediate, 2 target offset (?)
                        // would the offset go in param 3 maybe
                        Guy *pGuy = nullptr;
                        if (branchParam0 == 0) {
                            pGuy = this;
                        } else if (branchParam0 == 1) {
                            pGuy = pOpponent;
                        }
                        if (pGuy == nullptr) {
                            log(logErrors, "that height branch not gonna work");
                        } else {
                            if (branchParam1 == 1 && pGuy->getPosY().i() < branchParam2) {
                                doBranch = true;
                            }
                            if (branchParam1 == 2 && pGuy->getPosY().i() <= branchParam2) {
                                doBranch = true;
                            }
                            if (branchParam1 == 3 && pGuy->getPosY().i() > branchParam2) {
                                doBranch = true;
                            }
                            if (branchParam1 == 4 && pGuy->getPosY().i() >= branchParam2) {
                                doBranch = true;
                            }
                        }
                    }
                    break;
                case 13:
                    if (getPosY() <= Fixed(landingAdjust) && !preHit) { // it's technically landed, but like heavy buttslam checks one frame
                        if (branchParam0 == 1 && branchAction != 39 && branchAction != 40 && branchAction != 41) {
                            branchInducedLanding = true;
                        }
                        doBranch = true;
                    }
                    break;
                case 14:
                    if (touchedWall) {
                        doBranch = true;
                    }
                    break;
                case 16: // side
                    if (branchParam0 == 1 && !needsTurnaround()) {
                        doBranch = true;
                    }
                    if (branchParam0 == 2 && needsTurnaround()) {
                        doBranch = true;
                    }
                    if (branchParam0 == 3 && direction.i() > 0) {
                        doBranch = true;
                    }
                    if (branchParam0 == 4 && direction.i() < 0) {
                        doBranch = true;
                    }
                    break;
                case 17: // distance to opponent? maybe to other stuff too
                    if (pOpponent) {
                        if (branchParam0 == 7 || branchParam0 == 8) {
                            Fixed cornerWall = isProjectile ? projWallDistance : wallDistance;
                            if (direction < Fixed(0)) {
                                cornerWall = -cornerWall;
                            }
                            Fixed distToCorner = fixAbs(cornerWall - getPosX());
                            if (branchParam0 == 7) {
                                if (distToCorner >= branchParam1) {
                                    doBranch = true;
                                }
                            } else if (branchParam0 == 8) {
                                if (distToCorner <= branchParam1) {
                                    doBranch = true;
                                }
                            }
                        } else if (branchParam0 == 9 || branchParam0 == 10) {
                            Fixed distToOpponent = fixAbs(getPosX() - pOpponent->getPosX());
                            if (branchParam0 == 9) {
                                if (distToOpponent >= branchParam1) {
                                    doBranch = true;
                                }
                            } else if (branchParam0 == 10) {
                                if (distToOpponent <= branchParam1) {
                                    doBranch = true;
                                }
                            }
                        } else {
                            log(logUnknowns, "unknown type of distance branch");
                        }
                    } else {
                        log(logErrors, "dangling distance branch");
                    }
                    break;
                case 18:
                    if ((branchParam0 == -2147483647) && (branchParam1 == 2)) {
                        // sign change on vel? used for transitioning between rise and fall
                        if (startsFalling) {
                            doBranch = true;
                        }
                    } else {
                        log(logUnknowns, "unknown steer branch");
                    }
                    break;
                case 20:
                    if (branchParam3 == 1 || branchParam3 == 0) { // classic controls? is 0 catchall?
                        int inputToUse = currentInputOwnerSpace;
                        if (!(currentInputOwnerSpace & 0xF)) {
                            inputToUse |= 1<<30;
                        }
                        if (branchParam0 == 1) {
                            if (branchParam1 & 0xF && branchParam1 & 1<<30) {
                                // sagat sa2 branch has 'up or neutral' which seems busted? unless it's not or
                                branchParam1 &= ~1<<30;
                            }
                            if ((inputToUse & branchParam1) != 0 &&
                             (inputToUse & branchParam1 & 1<<30) == (branchParam1 & 1<<30)) {
                                doBranch = true;
                            }
                        } else if (branchParam0 == 0) {
                            if (!(inputToUse & branchParam1)) {
                                doBranch = true;
                            }
                        } else {
                            log(logUnknowns, "unknown input branch operation");
                        }
                        if (recordFrameTriggers) {
                            if (branchParam1 & 1<<30) {
                                if (branchParam0 == 1) {
                                    // we'll pick an arbitrary forward direction here to be anti-neutral
                                    dc.frameTriggers.insert(ActionRef(-FORWARD, 0));
                                } else if (branchParam0 == 0) {
                                    dc.frameTriggers.insert(ActionRef(-(~branchParam1 & 0x7FF), 0));
                                }
                            } else {
                                dc.frameTriggers.insert(ActionRef(-branchParam1, 0));
                            }
                        }
                    }
                    if (hitStun) {
                        // guard scripts have branches to switch guard? but theyre not supposed to work?
                        doBranch = false;
                    }
                    if (!preHit) {
                        // we take new input before advanceframe, check command post-bump only
                        doBranch = false;
                    }
                    break;
                case 21: // armor
                    if (armorThisFrame) {
                        if (branchParam1 == 0) {
                            doBranch = true;
                        }
                        if (branchParam1 & 1 && lastHitType == hit) {
                            doBranch = true;
                        }
                        if (branchParam1 & 2 && lastHitType == projectile) {
                            doBranch = true;
                        }
                    }
                    break;
                case 22: // atemi/counter
                    if (atemiThisFrame) {
                        if (branchParam1 & 1 && lastHitType != projectile) {
                            doBranch = true;
                        }
                        if (branchParam1 & 2 && lastHitType == projectile) {
                            doBranch = true;
                        }
                    }
                    if (branchParam1 & 4 && nullifiedGrabThisFrame) {
                        doBranch = true;
                    }
                    break;
                case 24: // gauge
                    {
                        Guy* pGuy = nullptr;

                        switch (branchParam0) {
                            case 0:
                                pGuy = this;
                                break;
                            case 1:
                            case 2: // todo hit target
                                pGuy = pOpponent;
                                break;
                            case 3:
                                pGuy = pParent;
                                break;
                        }

                        if (!pGuy) {
                            log(logErrors, "that gauge branch not gonna work");
                        }

                        int gaugeChecked = 0;
                        bool unhandledGauge = false;

                        switch (branchParam3) {
                            case 1:
                                gaugeChecked = pGuy->getHealth();
                                break;
                            case 2:
                                gaugeChecked = pGuy->getGauge();
                                break;
                            // where is 3 ?
                            case 4:
                                gaugeChecked = pGuy->getFocus();
                                break;
                            //case 5: // what is this? to see if it's gonna kill?
                            case 6:
                                gaugeChecked = pGuy->recoverableHealth;
                                break;
                            default:
                                unhandledGauge = true;
                                break;
                        }

                        if (unhandledGauge) {
                            log(logUnknowns, "unhandled gauge type " + std::to_string(branchParam3));
                        } else {
                            if (branchParam1 == 1 && gaugeChecked < branchParam2) {
                                doBranch = true;
                            }
                            if (branchParam1 == 2 && gaugeChecked <= branchParam2) {
                                doBranch = true;
                            }
                            if (branchParam1 == 3 && gaugeChecked > branchParam2) {
                                doBranch = true;
                            }
                            if (branchParam1 == 4 && gaugeChecked >= branchParam2) {
                                doBranch = true;
                            }
                        }
                    }
                    break;
                case 28:
                    if (styleInstall == branchParam0) {
                        doBranch = true;
                    }
                    break;
                case 29: // unique param
                    {
                        if (branchParam1 >= 0 && branchParam1 < uniqueParamCount) {
                            doBranch = conditionOperator(branchParam2, uniqueParam[branchParam1], branchParam3, "unique param");
                        }
                        // _only_ do the branch in prehit, opposite from usual
                        // needs checked before we've evaluated the eventkey that can bump unique
                        if (!preHit) {
                            doBranch = false;
                        }
                    }
                    break;
                case 30: // unique timer
                    if (uniqueTimer) {
                        if (conditionOperator(branchParam1, uniqueTimerCount, branchParam2, "unique timer")) {
                            doBranch = true;
                            // probably incorrect but would keep counting up forever for dhalsim
                            uniqueTimer = false;
                        }
                    } else {
                        log(logUnknowns, "unique timer branch not in timer?");
                    }
                    break;
                case 31: // todo loop count
                    break;
                case 35:
                    // random - todo prehit currently guarantees we do it once per frame
                    // but is it the right time in the frame?
                    if (preHit && pSim->GetRandom() < branchParam0) {
                        doBranch = true;
                    }
                    break;
                case 37:
                    // hit catch - maybe will need a separate 'hitgrabbed this frame' later?
                    if (grabbedThisFrame) {
                        doBranch = true;
                    }
                    if (branchParam0 != 0) {
                        log(logUnknowns, "unknown hit catch branch kind");
                    }
                    break;
                case 36:
                    if (grabbedThisFrame) {
                        doBranch = true;
                        if (branchParam0 == 2 && !hitPunishCounterThisMove) {
                            doBranch = false;
                        }
                        if (branchParam0 != 0 && branchParam0 != 2) {
                            log(logUnknowns, "unknown catch branch kind");
                        }
                        // todo it might be the hitstungrabbed stomping the other, last 'last throw type'
                        if (branchParam1 == 2 && !hitStunGrabbedThisFrame) {
                            doBranch = false;
                        }
                        if (branchParam1 == 1 && hitStunGrabbedThisFrame) {
                            doBranch = false;
                        }
                        if (branchParam1 > 2) {
                            log(logUnknowns, "unknown catch branch param2 kind");
                        }
                    }
                    break;
                case 40: // area target
                    if (pOpponent) {
                        int distX = branchParam2 & 0xFFFF;
                        int distY = (branchParam2 & 0xFFFF0000) >> 16;

                        int offsetX = branchParam1 & 0xFFFF;
                        if (offsetX > 0x8000) offsetX = -(0xFFFF - offsetX);

                        offsetX *= direction.i();

                        int offsetY = (branchParam1 & 0xFFFF0000) >> 16;
                        if (offsetY > 0x8000) offsetY = -(0xFFFF - offsetY);

                        // this is weird, but some ghosts are off by one if not for it
                        Fixed opponentPosX = pOpponent->getPosX() + (pOpponent->velocityX * pOpponent->direction);
                        Fixed opponentPosY = pOpponent->getPosY() + pOpponent->velocityY;

                        // and?
                        if (branchParam0 == 0 &&
                            (fixAbs(opponentPosX - Fixed(offsetX) - getPosX()) < Fixed(distX) &&
                            fixAbs(opponentPosY - Fixed(offsetY) - getPosY()) < Fixed(distY))) {
                            doBranch = true;
                        }

                        // or? no idea
                        // there's also branchParam3 that's 0 or 1 - they're both called AREA_ALL?
                        if (branchParam0 == 1 &&
                            (fixAbs(opponentPosX - Fixed(offsetX) - getPosX()) < Fixed(distX) ||
                            fixAbs(opponentPosY - Fixed(offsetY) - getPosY()) < Fixed(distY))) {
                            doBranch = true;
                        }
                    }
                    break;
                // case 42: // shot hit - broken, no known working use yet - probably should be on the proj itself like 45 below
                //     for ( auto minion : minions ) {
                //         if (minion->hitThisFrame) { // this frame? this move? no params observed
                //             doBranch = true;
                //         }
                //     }
                //     break;
                case 45:
                    if (isProjectile && (projHitCount == 0 || projHitCount < -1)) {
                        // log("hitcount=0 branch");
                        doBranch = true;
                    }
                    break;
                case 46: // counter..
                    if (branchParam0 == 1 && punishCounterThisFrame) {
                        doBranch = true;
                    }
                    break;
                case 47: // todo incapacitated
                    break;
                case 49: // status, used for at least hitstun - see jp sa3
                    {
                        // param0 = who's status - 0, self, 1 opponent, 2 "hit target", 3 owner
                        Guy *pGuy = pParent ? pParent.pGuy : this;
                        if (branchParam0 == 1 || branchParam0 == 2) {
                            // what's the delineation between opponent and hit target here?
                            pGuy = pOpponent;
                        }
                        if (pGuy == nullptr) {
                            log(logErrors, "that status branch not gonna work");
                        } else {
                            if (branchParam3 == 1) {
                                // just matching branch in jp SAA_LV3_START(1) for now
                                if (pGuy->hitStun) {
                                    doBranch = true;
                                }
                            } else {
                                log(logUnknowns, "unknown sort of status branch param3");
                            }
                            if (branchParam1) {
                                if (branchParam1 & (1 << (pGuy->getPoseStatus() - 1))) {
                                    doBranch = true;
                                }
                            }
                            if (branchParam4 & 1) {
                                if (pGuy->burnout) {
                                    doBranch = true;
                                }
                            } else if (branchParam4 & 4) {
                                if (pGuy->poisoned) {
                                    doBranch = true;
                                }
                            } else if (branchParam4 & 8) {
                                if (pGuy->debuffTimer > 0) {
                                    doBranch = true;
                                }
                            } else if (branchParam4 & 1024) {
                                if (!pGuy->poisoned) {
                                    doBranch = true;
                                }
                            } else if (branchParam4 & 2048) {
                                // bomb is gone/deleted
                                if (pGuy->debuffTimer == 0) {
                                    doBranch = true;
                                }
                            } else if (branchParam4 & 4096) {
                                // debuff runs out on its own (bomb auto-explode)
                                if (pGuy->debuffTimer == 1) {
                                    doBranch = true;
                                }
                            } else if (branchParam4 & 8192 && !preHit) {
                                // debuffed this frame? (bomb is replaced)
                                if (pGuy->debuffTimer == 300) {
                                    doBranch = true;
                                }
                            } else {
                                log(logUnknowns, "unknown sort of status branch param4");
                            }
                        }
                    }
                    break;
                case 50:
                    if (isProjectile && comboHits) {
                        doBranch = true;
                    }
                    break;
                case 52: // shot count
                    {
                        int count = 0;
                        Guy *pGuyMinions = this;
                        if (isProjectile && pParent) {
                            pGuyMinions = pParent;
                        }
                        for ( auto minion : pGuyMinions->dc.minions ) {
                            if (minion->limitShotCategory < 0) {
                                continue;
                            }
                            if (branchParam0 == minion->limitShotCategory) {
                                count++;
                            }
                        }
                        doBranch = conditionOperator(branchParam1, count, branchParam2, "shot count");

                        if (preHit) {
                            doBranch = false;
                        }
                    }
                    break;
                case 54: // touch, but really 'hit' with condition flags..
                    // branchParam1 set on some moves but unclear if used
                    if (branchParam0 == 0) {
                        branchParam0 = 255;
                    }
                    if (branchParam0 & (1<<0) && hitThisMove) {
                        doBranch = true;
                    }
                    if (branchParam0 & (1<<1) && hitCounterThisMove) {
                        doBranch = true;
                    }
                    if (branchParam0 & (1<<2) && hitPunishCounterThisMove) {
                        doBranch = true;
                    }
                    if (branchParam0 & (1<<3) && hasBeenBlockedThisMove) {
                        doBranch = true;
                    }
                    if (branchParam0 & (1<<4) && hitAtemiThisMove) {
                        doBranch = true;
                    }
                    if (branchParam0 & (1<<5) && hitArmorThisMove) {
                        doBranch = true;
                    }
                    if (branchParam0 & (1<<6) && hasBeenParriedThisMove) {
                        doBranch = true;
                    }
                    if (branchParam0 & (1<<7) && hasBeenPerfectParriedThisMove) {
                        doBranch = true;
                    }

                    if (preHit) {
                        doBranch = false;
                    }
                    break;
                case 63:
                    // what's the difference between this and 20?
                    // this is used for backthrow, the other thing for held buttons
                    if (branchParam2 == 1 && (lastTriggerInput & branchParam1) == branchParam1) {
                        doBranch = true;
                    }
                    if (branchParam4 == 1) {
                        log(logUnknowns, "unsupported triggerinput op");
                    }
                    // todo fix this maybe at some point..
                    // if (recordFrameTriggers) {
                    //     dc.frameTriggers.insert(ActionRef(-branchParam1, 0));
                    // }
                    break;
                default:
                    log(logUnknowns, "unsupported branch id " + std::to_string(branchType) + " type " + branchKey.typeName);
                    break;
        }

        if (doBranch) {

            if (keepFrame) {
                if (branchFrame >= 1) { // only -1 is considered?
                    branchFrame = 0;
                }
                int frameBias = branchFrame;
                if (preHit) {
                    branchFrame = currentFrame + frameBias;
                } else {
                    branchFrame = currentFrame + 1 + frameBias;
                }
                if (branchFrame < 0) {
                    branchFrame = 0;
                }
            }

            if (branchAction == currentAction && keepFrame) {
                log(logBranches, "noop branch - branch type inhibit?");
            } else {
                if (branchAction == currentAction) {
                    log(logBranches, "branching to frame " + std::to_string(branchFrame) + " type " + std::to_string(branchType));
                    currentFrame = (branchFrame && !preHit) ? branchFrame - 1 : branchFrame;
                    currentFrameFrac = Fixed(currentFrame);
                    actionSpeed = Fixed(1); // todo right?
                    actionInitialFrame = -1;
                } else {
                    log(logBranches, "branching to action " + std::to_string(branchAction) + " type " + std::to_string(branchType));
                    nextAction = branchAction;
                    nextActionFrame = branchFrame;
                    if (opponentAction) {
                        nextActionOpponentAction = true;
                    }
                }
                deniedLastBranch = false;
                keepPlace = branchKey.keepPlace;
                if (branchInducedLanding) {
                    actionDisabledFrames = 3;
                    resetActionDisabledFramesOnTransition = true;
                    if (hitAtemiThisMove) {
                        actionDisabledFrames++;
                        resetActionDisabledFramesOnTransition = false;
                    }
                    log(logTriggers, "disabling actions for " + std::to_string(actionDisabledFrames) + " frames due to landing branch");
                }
                if (branchKey.advanceCombo) {
                    AdvanceScalingTriggerID();
                    appliedScaling = false;
                }
            }

            // FALL THROUGH - there might be another branch that works later for this frame
            // it should take precedence (if branchType higher?) - see mai's charged fan projectile
            maxBranchType = branchType;
        } else {
            if (branchType != 1) {
                deniedLastBranch = true;
            }
        }
    }
}

void Guy::DoFocusRegen()
{
    bool doRegen = (!warudo || tokiWaUgokidasu) && focusRegenCooldown == 0 && !focusRegenCooldownTicking;
    if ((!superAnimation || !pSim->match) && (driveRushCancel || (pOpponent && pOpponent->driveScaling))) {
        doRegen = false;
    }
    if (superFreeze || (pOpponent && pOpponent->warudo)) {
        doRegen = false;
    }

    if (doRegen) {
        int focusRegenAmount = burnout ? 50 : 40;

        if (getAirborne()) {
            focusRegenAmount = 20;
            //log(logResources, "focus regen airborne");
        }
        if (hitStun && !blocking && (currentAction != 39)) {
            bool burnoutState = burnout;
            if (opponentAction) {
                burnoutState = false;
            }
            focusRegenAmount = burnoutState ? 25 : 20;
            //log(logResources, "focus regen hitstun");
        }
        // magic walking forward for 10f rule - there might be a 'walk forward' tag we can use instead?
        if (currentAction == 10 || (currentAction == 9 && currentFrame >= 10)) {
            focusRegenAmount *= 2;
        }

        setFocus(focus + focusRegenAmount);
        log(logResources, "focus regen +" + std::to_string(focusRegenAmount) + " (clamp), total " + std::to_string(focus));
    }
}

bool Guy::AdvanceFrame(bool advancingTime, bool endHitStopFrame, bool endWarudoFrame)
{
    if (pOpponent && pOpponent->wallStopped && pOpponent->stunned) {
        return true;
    }

    if (parryFreeze) {
        parryFreeze--;
    }

    if (parryFreeze) {
        return true;
    }
    // if this is the frame that was stolen from beginning hitstop when it ends, don't
    // add pending hitstop yet, so we can play it out fully, in case hitstop got added
    // again just now - lots of DR cancels want one frame to play out when they add
    // more screen freeze at the exact end of hitstop
    if (advancingTime) {
        //bool appliedPendingHitstop = false;
        if (!endHitStopFrame && !endWarudoFrame) {
            if (pendingHitStop) {
                if (pendingHitStop > hitStop) {
                    hitStop = pendingHitStop;
                    //appliedPendingHitstop = true;
                }
                pendingHitStop = 0;
            }
        }
        if (!endHitStopFrame && !endWarudoFrame) {
            // time stops
            if (pendingWarudo) {
                warudo = true;
                strikeProtectionFrames = 0; // todo wtf? but what else does it on alex lvl2 from backdrop?
                pendingWarudo = false;
            }
            if (superDefrost) {
                superFreeze = false;
                superDefrost = false;
            }
        }

        bool tickRegenCooldown = true;
        if ((getWarudo() && !tokiWaUgokidasu) || superFreeze) {
            tickRegenCooldown = false;
        }
        if (pOpponent && ((pOpponent->getWarudo() && !pOpponent->tokiWaUgokidasu) || pOpponent->superFreeze || pOpponent->pendingWarudo)) {
            tickRegenCooldown = false;
        }
        if (focusRegenCooldownFrozen) {
            tickRegenCooldown = false;
        }
        if (endHitStopFrame || endWarudoFrame) {
            tickRegenCooldown = false;
        }
        if (deferredFocusCost) {
            tickRegenCooldown = false;
        }
        if (tickRegenCooldown) {
            if (focusRegenCooldown > 0) {
                focusRegenCooldown--;
                focusRegenCooldownTicking = true;
                log(logResources, "regen cooldown tick down " + std::to_string(focusRegenCooldown));
                // if (getHitStop() > 1 && focusRegenCooldown == 0) {
                //     focusRegenCooldown = 1;
                //     log(logResources, "final regen cooldown tick down undone bc hitstop");
                // }
            } else {
                focusRegenCooldownTicking = false;
            }
        }
    }

    if (advancingTime && deferredFocusCost > 0) {
        log(logResources, "inverting deferred cost");
        deferredFocusCost = -deferredFocusCost;
    }

    if (advancingTime && warudoFrames > 0) {
        warudoFrames--;
        if (warudoFrames == 0) {
            tokiWaUgokidasu = true;
        }
    }

    if (getHitStop() || getWarudo()) {
        if (tokiWaUgokidasu) {
            // time has begun to move again
            warudo = false;
            // leave tokiWaUgokidasu set for RunFrame to know this happened
        }
        // if we just entered hitstop, don't go to next frame right now
        // we want to have a chance to get hitstop input before triggers
        // we'll re-run it in RunFrame
        return true;
    }

    if (isProjectile && spawnedPostHit) {
        spawnedPostHit = false;
        return true; // skip this one
    }

    bool doTriggers = true;
    if (actionDisabledFrames) {
        log(logTriggers, "actions disabled " + std::to_string(actionDisabledFrames));
        doTriggers = false;
    }

    int curNextAction = nextAction;
    didTrigger = false;
    if (doTriggers) {
        DoTriggers(1);
    }
    if (nextAction != curNextAction) {
        didTrigger = true;
    }

    curNextAction = nextAction;
    bool didBranch = false;
    if (!didTrigger && nextAction == -1) {
        DoBranchKey();
        if (nextAction != curNextAction) {
            didBranch = true;
        }
    }
    Fixed currentSpeed = actionSpeed;
    if (currentFrame == 0 && actionInitialFrame != -1) {
        currentSpeed = Fixed(actionInitialFrame);
        actionInitialFrame = -1;
    } else if (currentFrame >= (pCurrentAction->recoveryEndFrame - 1)) {
        currentSpeed = Fixed(1);
    }
    currentFrameFrac += currentSpeed;
    //log(logErrors, "currentFrameFrac " + std::to_string(currentFrameFrac.f()) + " " + std::to_string(currentFrameFrac.data));
    currentFrame = currentFrameFrac.i();

    // evaluate branches after the frame bump, branch frames are meant to be elided afaict
    if (!didTrigger && !didBranch && nextAction == -1) {
        curNextAction = nextAction;
        DoBranchKey(true);
        if (nextAction != curNextAction) {
            didBranch = true;
        }
    }

    if (advancingTime) {
        if (isProjectile) {
            if (!didBranch && projHitCount == 0) {
                if (pCurrentAction->pProjectileData && pCurrentAction->pProjectileData->flags & (1<<1)) {
                    projHitCount = -2;
                    // stop counting?
                    limitShotCategory = -1;
                } else {
                    return false; // die
                }
            }

            projLifeTime--;
            if (!didBranch && projLifeTime <= 0) {
                return false;
            }

            if (pParent && pOpponent && pCurrentAction && pCurrentAction->pProjectileData) {
                int rangeB = pCurrentAction->pProjectileData->rangeB;

                Fixed bothPlayerPos = pParent->pOpponent->getLastPosX(true) + pParent->getLastPosX(true);
                Fixed screenCenterX = bothPlayerPos / Fixed(2);
                int fixedRemainder = bothPlayerPos.data - screenCenterX.data * 2;
                screenCenterX.data += fixedRemainder;
                screenCenterX = fixMax(-maxScreenCenterDisplacement, screenCenterX);
                screenCenterX = fixMin(maxScreenCenterDisplacement, screenCenterX);

                if (getPosX() > screenCenterX + maxProjectileDistance + Fixed(rangeB) ||
                    getPosX() < screenCenterX - maxProjectileDistance - Fixed(rangeB)) {
                    return false;
                }
            }
        }

        if (die) {
            return false;
        }
    }

    bool doHitStun = advancingTime || hitStun == 1;

    if (landed) {
        if (!hitStun) {
            // non-empty jump landing
            log(logTriggers, "disabling movement due to non-empty landing");
            movementDisabledFrames = 3 + 1; // 3, but we decrement in RunFrame
        }

        jumped = false;

        DoInstantAction(587); // IMM_LANDING - after style thing below or before?
        if ( resetHitStunOnLand ) {
            hitStun = 1;
            resetHitStunOnLand = false;
            // process hitstun from 1>0 below to make the transition happen
            doHitStun = true;
        }
        if ( airActionCounter ) {
            airActionCounter = 0;
        }
        if (styleInstall >= 0 && (size_t)styleInstall < pCharData->styles.size()) {
            StyleData &style = pCharData->styles[styleInstall];
            if (style.terminateState == 0x3ff1fffffff) {
                // todo fix check here, refers to some action status tracking?
                RevokeStyle();
            }
        }

        if (isProjectile && nextAction == -1 && !(pCurrentAction->pProjectileData && pCurrentAction->pProjectileData->flags & (1<<14))) {
            // no landing branch, hit the ground and fade off
            return false;
        }
    }

    if (currentAction == 294 && (landed || !airborne)) {
        nextAction = 353;
        resetHitStunOnTransition = true;
        knockDown = true;
    }

    if (wallStopped) {
        velocityX = Fixed(0);
        velocityY = Fixed(0);
        accelX = Fixed(0);
        accelY = Fixed(0);
    }

    bool triggerWallStop = touchedWall || wasOnWall() || screenSplat;
    screenSplat = false;
    if (wallSplat && tumbleFrames && tumbleFrames < 10) {
        triggerWallStop = false;
    }

    if ((wallBounce || wallSplat) && triggerWallStop && !stunned) {
        if (wallSplat && stunSplat && burnout) {
            stunned = true;
        }
        wallStopped = wallBounce || airborne;
        if (wallSplat) {
            if (airborne) {
                // todo what's the burnout stun sequence there?
                if (currentAction == 289) {
                    // tumble splat crumple
                    nextAction = 291;
                    splatKnockDownFrames -= tumbleFrames;
                    tumbleFrames = 0;
                    resetHitStunOnTransition = true;
                    knockDown = true;
                    wallSplat = false;
                    wallStopped = false;
                    wallStopFrames = 0;
                    velocityX = Fixed(0);
                    accelX = Fixed(0);
                } else {
                    nextAction = 285;
                    resetHitStunOnLand = true;
                }
                hitStun = 50000;
                knockDown = true;
                if (splatKnockDownFrames > 0) {
                    knockDownFrames = splatKnockDownFrames;
                }
                splatKnockDownFrames = 0;
            } else {
                if (stunned) {
                    nextAction = 293;
                } else {
                    nextAction = 145;
                    resetHitStunOnTransition = true;
                    knockDown = true;
                    wallSplat = false;
                    wallSplatScaling = false;
                    wallSlamScaling = true;
                }
                // crumple
                blocking = false;
                hitStun = 50000;
                stunSplat = false;
            }
        } else {
            nextAction = 256;
        }
        if (wallLoopProtection && wallStopped) {
            juggleCounter += 100;
        }
    }

    if (tumbleFrames && !tumble) {
        tumbleFrames++;
    }

    if (stunned && currentAction == 293 && currentFrame == 8) {
        wallStopped = true;
    }

    if (wallStopped) {
        wallStopFrames--;
        if (wallStopFrames <= 0) {
            if (wallSplat) {
                if (stunned) {
                    nextAction = 294;
                } else {
                    nextAction = 287;
                }
                wallSplat = false;
                if (getAirborne() || getPosY() > Fixed(0)) {
                    forceCancelAccel = true;
                    cancelAccelY.data = -39497; // todo -0.6ish ? magic gravity constant?
                }
            } else {
                nextAction = 235; // combo/bounce state

                velocityX = wallBounceVelX;
                accelX = wallBounceAccelX;
                velocityY = wallBounceVelY;
                accelY = wallBounceAccelY;

                wallBounce = false;
                wallBounceVelX = 0.0f;
                wallBounceAccelX = 0.0f;
                wallBounceVelY = 0.0f;
                wallBounceAccelY = 0.0f;
            }
            wallStopped = false;
            wallLoopProtection = true;
        }
    }

    bool doSlideBounce = false;

    if (bounced || !airborne) {
        if (groundBounce) {
            nextAction = 350; // combo/bounce state
            if (backDamage) {
                nextAction = 351;
            }

            velocityX = groundBounceVelX;
            accelX = groundBounceAccelX;
            velocityY = groundBounceVelY;
            accelY = groundBounceAccelY;

            if (groundBounceVelY == Fixed(0) && groundBounceAccelY == Fixed(0)) {
                // weird one-frame bounce i guess? see blanka air throw
                hitStun = 1;
            } else {
                hitStun += 500000;
                resetHitStunOnLand = true;
            }

            if (recoverForward && needsTurnaround()) {
                // todo do we need to consume something here? or leave recoverForward until final landing
                log(logTransitions, "bounce switchDirection!");
                switchDirection();
            }

            groundBounce = false;
            groundBounceVelX = 0.0f;
            groundBounceAccelX = 0.0f;
            groundBounceVelY = 0.0f;
            groundBounceAccelY = 0.0f;
        } else if (tumble) {
            nextAction = 289;
            tumble = false;
            hitStun = knockDownFrames;
            knockDownFrames = 27;

            velocityX = groundSlideVelX;
            groundSlideVelX = 0.0f;
        } else if (slide) {
            doSlideBounce = true;
        }

        bounced = false;
    }

    if (slide && (doSlideBounce || !airborne)) {
        nextAction = 333;
        slide = false;
        hitStun = knockDownFrames;
        knockDownFrames = afterSlideKnockDownFrames;
        afterSlideKnockDownFrames = 0;

        velocityX = groundBounceVelX;
        accelX = groundBounceAccelX;

        groundBounceVelX = Fixed(0);
        groundBounceAccelX = Fixed(0);
    }

    if (currentAction == 33 && jumpDirection == 0 && currentInput & 1) {
        // one opportunity to adjust neutral jump direction during prejump
        if (currentInput & 4) {
            jumpDirection = -1;
        } else if (currentInput & 8) {
            jumpDirection = 1;
        }
    }

    if (pCharData->canWallJumpDyn && !didTrigger && !noWallJump && (currentAction == 36 || currentAction == 37 || currentAction == 38)) {
        int input = currentInput;
        if (direction < Fixed(0)) {
            input = invertDirection(currentInput); // to stage space
        }
        bool doWallJump = false;
        // todo stage boundary, etc
        if ((onLeftWall() || onLeftScreenWall) && (input & 0xF) == (UP|FORWARD)) {
            doWallJump = true;
            if (direction < Fixed(0)) {
                switchDirection();
            }
        }
        if ((onRightWall() || onRightScreenWall) && (input & 0xF) == (UP|BACK)) {
            doWallJump = true;
            if (direction > Fixed(0)) {
                switchDirection();
            }
        }
        if (doWallJump) {
            nextAction = 47;
        }
    }

    bool disableMovement = false;
    if (pCurrentAction && currentFrame >= pCurrentAction->actionFrameDuration && nextAction == -1)
    {
        if (currentAction == 332) {
            nextAction = 333;
            knockDown = true;
            hitStun = knockDownFrames;
            knockDownFrames = afterSlideKnockDownFrames;
            afterSlideKnockDownFrames = 0;

            velocityX = groundBounceVelX;
            accelX = groundBounceAccelX;

            groundBounceVelX = Fixed(0);
            groundBounceAccelX = Fixed(0);

            steerDisabledFrames = 1;
            velocityX -= accelX;
        } else if ((currentAction == 330 || currentAction == 331) && hitStun) {
            nextAction = currentAction + 6;
            velocityX = Fixed(0);
        } else if (currentAction == 320 || currentAction == 321) {
            disableMovement = true; // movement disabled the frame you come out of tech?
            nextAction = 1;
        } else if (currentAction >= 251 && currentAction <= 253) {
            nextAction = currentAction - 21;
        } else if (currentAction == 47) {
            nextAction = 48;
        } else if ( currentAction == 33 || currentAction == 34 || currentAction == 35 ) {
            // If done with pre-jump, transition to jump
            if ( currentAction == 33) {
                if (jumpDirection == 0) {
                    nextAction = 36;
                } else if (jumpDirection == 1) {
                    nextAction = 37;
                } else {
                    nextAction = 38;
                }
            } else {
                nextAction = currentAction + 3;
            }
            // magic that seems specific to normal jumps
            steerDisabledFrames = 1;
            // because of it, we won't actually be y>0, but we still need to be counted airborne
            airborne = true;
        } else if (currentAction == 5) {
            nextAction = 4; // finish transition to crouch
        } else if (!opponentAction && !getAirborne() && !isProjectile && ((pCurrentAction->loopPoint != -1 && (loopCount == -1 || loopCount > 0)) || hitStun)) {
            currentFrame = pCurrentAction->loopPoint;
            if (currentFrame == -1) {
                currentFrame = 0;
            }
            currentFrameFrac = Fixed(currentFrame);
            hasLooped = true;
            log(logTransitions, "looped!!!");
            if (loopCount > 0) {
                loopCount--;
            }
        } else if ((isProjectile && loopCount == 0) || (pParent && !isProjectile)) {
            if (advancingTime) {
                return false; // die if minion at end of script
            }
        } else if (blocking) {
            // ???
            nextAction = currentAction + 1;
        } else if (wallStopped || locked || airborne || opponentAction || (isProjectile && loopCount == -1)) {
            // freeze time at the end there, hopefully a branch will get us when we land :/
            // should this apply in general, not just airborne?
            currentFrame--;
            currentFrameFrac = Fixed(currentFrame);
        } else if (parrying) {
            nextAction = 481;
        } else {
            nextAction = 1;
        }

        if (resetHitStunOnTransition) {
            hitStun = 1;
            resetHitStunOnTransition = false;
            nextAction = 1;
        }
    }

    if (advancingTime && throwProtectionFrames) {
        throwProtectionFrames--;
    }

    if (advancingTime && strikeProtectionFrames) {
        strikeProtectionFrames--;
    }

    curNextAction = nextAction;
    // save last pos before any movement down there that should really be in the next runframe
    // otherwise our last pos will be beyond the worldphysics wall and drag the opponent around
    if (advancingTime) {
        lastPosX = getPosX();
        lastPosY = getPosY();
    }

    if (doHitStun && hitStun > 0)
    {
        hitStun--;
        if (hitStun == 0)
        {
            if (crouching) {
                if (!(currentInput & DOWN)) {
                    nextAction = 6;
                } else {
                    // todo figure out how to preserve fluff frames there?
                    nextAction = 4;
                }
            }
            if (knockDown) {
                Fixed prevVelX = velocityX;
                if (!landed && (currentAction == 350 || currentAction == 351)) {
                    // see 'weird one-frame bounce' :/
                    posX = posX + (velocityX + accelX) * direction;
                }
                accelX = Fixed(0);
                accelY = Fixed(0);
                velocityX = Fixed(0);
                velocityY = Fixed(0);

                // can't believe we have to do that, looking at you spds
                posY = Fixed(0);
                airborne = false;

                if (knockDownFrames) {
                    hitStun = knockDownFrames;
                    knockDownFrames = 0;
                    nextAction = backDamage ? 331 : 330;
                    knockDownFrameCounter = pSim->frameCounter;
                    bool slide = false;
                    if (groundSlideVelX != Fixed(0)) {
                        slide = true;
                        velocityX = groundSlideVelX;
                        groundSlideVelX = Fixed(0);
                    }
                    // nage slide or tumble
                    if ((throwRelease == 3 && !landed) || (nageKnockdown && slide) || (currentAction == 289)) {
                        // one last slide tic from whatever previous vel
                        posX = posX + (prevVelX * direction);
                        // the next slide starts a frame after?
                        steerDisabledFrames = 1;
                    }
                    isDown = true;
                } else {
                    int searchWindow = 10;
                    if (knockDownFrameCounter != 0) {
                        searchWindow += pSim->frameCounter - knockDownFrameCounter;
                        knockDownFrameCounter = 0;
                    }
                    if (dc.inputBuffer.size() < (size_t)searchWindow) {
                        searchWindow = dc.inputBuffer.size();
                    }
                    bool backroll = false;
                    for (int i = 0; i < searchWindow && !noBackRecovery; i++) {
                        int input = dc.inputBuffer[i] & (LP+MP+HP+LK+MK+HK);
                        if (dc.inputBuffer[i] & FROZEN && (size_t)searchWindow < dc.inputBuffer.size()) {
                            searchWindow++;
                            //log(logErrors, "extending backroll window frozen " + std::to_string(searchWindow));
                        }
                        if (std::bitset<32>(input).count() >= 2) {
                            backroll = true;
                        }
                    }
                    if (backroll) {
                        nextAction = !recoverReverse ? 344 : 342;
                        if (backDamage) {
                            nextAction += 1;
                        }
                    } else {
                        nextAction = backDamage ? 341 : 340;
                    }
                    if (prevVelX != Fixed(0)) {
                        // one last slide tic
                        posX = posX + (prevVelX * direction);
                    }
                    if (backroll && needsTurnaround()) {
                        log(logTransitions, "backroll switchDirection!");
                        switchDirection();
                    }
                    knockDown = false;

                    resetComboCount = true;
                    strikeProtectionFrames = 0;
                }

                nageKnockdown = false;

                if (recoverForward && needsTurnaround()) {
                    log(logTransitions, "wakeup switchDirection!");
                    switchDirection();
                    velocityX *= Fixed(-1);
                }
                if (innerDirection != direction) {
                    log(logTransitions, "wakeup inner switchDirection!");
                    switchDirection();
                }
            } else {
                blocking = false;
                if (parrying) {
                    if (burnout || (currentInput & (32+256)) != 32+256) {
                        nextAction = 482;
                        parrying = false;
                        if (successfulParry) {
                            // // override to lower amount without helper
                            // focusRegenCooldown = 20;
                            // focusRegenCooldownFrozen = false;
                        }
                    } else {
                        // entering a new parry, clear successful bit
                        if (!parryHoldFreebieFrames) {
                            subjectToParryRecovery = true;
                        }
                    }
                }

                if (pOpponent) {
                    pOpponent->driveRushCancel = false;
                    pOpponent->parryDriveRush = false;
                }

                throwProtectionFrames = 2;
                log (logTransitions, "2f throw protection applied!");
            }
        }
    }

    if (!hitStun && parrying && (burnout || (currentInput & (32+256)) != 32+256)) {
        bool underMinimumTime = true;
        if ((currentAction != 480 && currentAction != 489) || currentFrame >= 12) {
            underMinimumTime = false;
        }
        if (nextAction == 480 || nextAction == 489) {
            underMinimumTime = true;
        }
        if (burnout || !underMinimumTime) {
            parrying = false;
            nextAction = 482; // DPA_STD_END
        }
    }

    if (parrying && parryHoldFreebieFrames) {
        parryHoldFreebieFrames--;
        if (!parryHoldFreebieFrames) {
            subjectToParryRecovery = true;
        }
    }

    bool couldAct = canAct();
    bool canProxGuard = !didTrigger && !hitStun && (couldAct || currentAction == 39 || currentAction == 40 || currentAction == 41);
    // positionProxGuarded lets uncrouchable protection work immediately on wakeup
    // it's possible this isn't strictly correct but in practice if there are hurtboxes the position is in there
    bool proxGuarded = hurtBoxProxGuarded || positionProxGuarded;
    if (proxGuarded && canProxGuard && (currentInput & BACK) && !(currentInput & UP)) {
        // it seems to branch as needed between stand/crouch?
        nextAction = 171;
        blocking = true;

        log(logHits, "proximity guard!");
    }

    if (!didTrigger && blocking && !hitStun && (!proxGuarded || !(currentInput & BACK) || (currentInput & UP))) {
        // was proximity guard, can act now
        blocking = false;
        nextAction = 1;
    }

    bool crouchingNow = false;
    bool movingForward = false;
    bool movingBackward = false;
    bool canMoveNow = false;

    canMoveNow = canMove(crouchingNow, movingForward, movingBackward);
    bool applyFreeMovement = freeMovement && !didTrigger && !movementDisabledFrames && !hitStun && !blocking;
    if (nextAction != -1) {
        applyFreeMovement = false;
    }

    if (disableMovement) {
        canMoveNow = false;
        applyFreeMovement = false;
    }
    
    if (canMoveNow || freeMovement) {
        crouching = crouchingNow;
    }

    bool moveTurnaround = false;

    // process movement if any
    if ( canMoveNow || applyFreeMovement)
    {
        if ( !couldMove ) {
            recoveryTiming = pSim->frameCounter;
        }
        // reset status - recovered control to neutral
        jumped = false;
        blocking = false;
        isDown = false;

        if (styleInstall >= 0 && (size_t)styleInstall < pCharData->styles.size()) {
            StyleData &style = pCharData->styles[styleInstall];
            if (style.terminateState & 0xffffffff) {
                // todo fix check here, but close enough - the first like 26 bits are different movement
                RevokeStyle();
            }
        }

        Fixed turnAroundThreshold = Fixed(10);

        if (dc.inputBuffer.size() > 1 &&
            (dc.inputBuffer[1] & (FORWARD|BACK)) == 0 &&
            (currentInput & (FORWARD|BACK)) != 0) {
            // if we just tapped a movement key, instantly turn around
            turnAroundThreshold = Fixed(0);
        }

        if (canMoveNow) {
            isDrive = false;
            wasDrive = false;
            moveTurnaround = needsTurnaround(turnAroundThreshold);
        }

        int moveInput = currentInput;
        if (movingForward && inputSideFlipped && (currentInput & BACK)) {
            // walked under, keep going
            moveInput = invertDirection(moveInput);
        }
        bool crouchingFluffFrames = forcedPoseStatus == 2 && fluffFrames();

        if ( moveInput & 1 ) {

            jumped = true;
            // jump is trigger-ish - anything we should do here?

            if ( moveInput & 4 ) {
                jumpDirection = -1;
                nextAction = 35; // BAS_JUMP_B_START
            } else if ( moveInput & 8 ) {
                jumpDirection = 1;
                nextAction = 34; // BAS_JUMP_F_START
            } else {
                jumpDirection = 0;
                nextAction = 33; // BAS_JUMP_N_START
            }
        } else if ( moveInput & 2 ) {
            if ( !crouchingFluffFrames && !crouching ) {
                crouching = true;
                if (forcedPoseStatus == 2 && currentAction != 6) {
                    nextAction = 4; // crouch loop after the first sitting down anim if already crouched
                } else {
                    nextAction = 5; // BAS_STD_CRH
                }
            }
        } else if ( moveInput & 4 || moveInput & 8 ) {
            if ( moveInput & 4 && !movingBackward ) {
                nextAction = 13; // BAS_BACKWARD_START
            }
            if ( moveInput & 8 && !movingForward) {
                nextAction = 9; // BAS_FORWARD_START
            }
        } else {
            if ( !(moveInput & 4) && movingBackward ) {
                nextAction = 15; // BAS_BACKWARD_END
            }
            if ( !(moveInput & 8) && movingForward ) {
                nextAction = 11; // BAS_FORWARD_END
            }
            if (!(moveInput & 2) && (crouching || getCrouching()) && currentAction != 6) {
                nextAction = 6;
            }
        }
    }

    if ((couldAct && (comboHits || comboDamage)) || resetComboCount) {
        if ( comboHits) {
            log(logErrors, " combo hits " + std::to_string(comboHits) + " damage " + std::to_string(comboDamage));
        }
        comboDamage = 0;
        comboHits = 0;
        currentScaling = 0;
        weirdThirdHitPendingScaling = 0;
        driveScaling = false;
        superGainScaling = 100;
        resetComboCount = false;
        lastDamageScale = 0;
        chainComboMask = 0;

        lastHitType = none;
        comboHitTypeMask = 0;

        if (pOpponent && pOpponent->uniqueID == 0) {
            pSim->comboProbe.gaugeGain = 0;
            pSim->comboProbe.focusGain = 0;
            pSim->comboProbe.focusDmg = 0;
            pSim->comboProbe.focusSpend = 0;
            pSim->comboProbe.gaugeSpend = 0;
        }

        juggleCounter = 0;
        pAttacker = nullptr;
        wallBounce = false; // just in case we didn't reach a wall
        wallSplat = false;
        wallSplatScaling = false;
        wallSlamScaling = false;
        stunSplat = false;
        wallLoopProtection = false;
        splatKnockDownFrames = 0;
        if (stunned) {
            burnout = false;
            stunned = false;
            focus = maxFocus;
        }

        if (pOpponent) {
            pOpponent->driveRushCancel = false;
            pOpponent->parryDriveRush = false;
            pOpponent->appliedScaling = false;
            for (Guy *pMinion : pOpponent->getMinions()) {
                pMinion->appliedScaling = false;
            }
        }
    }

    if (couldAct) {
        perfectScaling = false;
        chainComboMask = 0;

        DoInstantAction(584); // TO_NORMAL ? todo only on edge?
    }

    if (couldAct && wasHit) {
        int advantage = pSim->frameCounter - pOpponent->recoveryTiming;
        std::string message = "recovered! adv " + std::to_string(advantage);
        log(logErrors, message );

        throwRelease = 0;
        juggleCounter = 0;
        pAttacker = nullptr;
        wallBounce = false; // just in case we didn't reach a wall
        wallSplat = false;
        wallSplatScaling = false;
        wallSlamScaling = false;
        wallLoopProtection = false;
        stunSplat = false;
        splatKnockDownFrames = 0;
        if (stunned) {
            burnout = false;
            stunned = false;
            focus = maxFocus;
        }

        if (pOpponent) {
            pOpponent->driveRushCancel = false;
            pOpponent->parryDriveRush = false;
            pOpponent->appliedScaling = false;
            for (Guy *pMinion : pOpponent->getMinions()) {
                pMinion->appliedScaling = false;
            }
        }

        wasHit = false;

        if (!throwProtectionFrames) {
            // if we didnt just recover out of hitstun, apply the generic 1f 
            throwProtectionFrames = 1;
            log (logTransitions, "1f throw protection applied!");
        }

        if (neutralMove != 0) {
            std::string moveString = pCharData->vecMoveList[neutralMove];
            int actionID = atoi(moveString.substr(0, moveString.find(" ")).c_str());
            nextAction = actionID;
        }
    }

    if (curNextAction != nextAction) {
        nextActionFrame = 0;
    }

    bool didTransition = false;

    if (doTriggers && !didTrigger && couldAct && nextAction == -1) {
        // can run deferred trigger if going into fluff frames now
        DoTriggers();
        if (nextAction != -1) {
            didTrigger = true;
        }
    }

    if (nextAction == -1 && noAutoTurn) {
        moveTurnaround = false;
    }

    if (nextAction == -1 && moveTurnaround) {
        nextAction = crouching ? 8 : 7;
    }

    bool doingThrowTech = false;
    Fixed throwTechOrigin = Fixed(0);
    if (nextAction == 321) {
        // if we're about to get throw teched.. do placekey at the bumped frame to determine origin
        DoPlaceKey();
        doingThrowTech = true;
        throwTechOrigin = getPosX();
    }

    if (nextAction != -1 && currentAction >= 340 && currentAction <= 345) {
        isDown = false;
    }

    // transition point!
    if (nextAction != -1) {
        NextAction(didTrigger, didBranch);
        didTransition = true;
    }

    if (doingThrowTech) {
        posX = throwTechOrigin + (Fixed(50) * -direction);
        if (pOpponent) {
            // think this should be pretty ordering impervious at this stage?
            pOpponent->posX = throwTechOrigin + (Fixed(50) * direction);
            pOpponent->posOffsetX = Fixed(0);
            pOpponent->bgOffsetX = Fixed(0);
        }
    }

    // throw tech delayed pushback
    if ((currentAction == 321 || currentAction == 320) && currentFrame == 1) {
        hitVelX = Fixed(-13) * direction;
        hitAccelX = Fixed(1) * direction;
    }

    if (moveTurnaround || (needsTurnaround() && (didTrigger && (canMoveNow || freeMovement)))) {
        log(logTransitions, "move switchDirection!");
        switchDirection();
    }

    // specifically go through ignore hitstop here as we want it to be added to the buffer
    if (hitStop == 0) {
        timeInHitStop = 0;
    }

    // give the first frame an opportunity ot branch
    DoBranchKey(true);
    if (nextAction != -1) {
        didBranch = true;
    }

    bool didRecoveryTrigger = false;

    curNextAction = nextAction;
    if (doTriggers && !didTrigger && didTransition && (canMoveNow || proxGuard())) {
        DoTriggers();
        if (nextAction != curNextAction) {
            didTrigger = true;
            didRecoveryTrigger = true;
        }
    }

    // if successful, eat this frame away and go right now
    if (nextAction != -1) {
        NextAction(didTrigger, didBranch, true);
        didTransition = true;
            if (didRecoveryTrigger) {
            DoBranchKey(true);
            if (nextAction != -1) {
                didBranch = true;
                NextAction(didTrigger, didBranch, true);
                didTransition = true;
            }
        }
    }

    if (((!didTrigger && !didBranch && didTransition && currentAction != 482) || canMoveNow) && focusRegenCooldownFrozen && advancingTime) {
        // if we recovered out of an OD move - trigger handled directly in execute
        focusRegenCooldownFrozen = false;
        log(logResources, "regen cooldown unfrozen (recovered out of freeze move)");
    }

    // training mode refill, immediately start regen on recovery
    // if (!couldMove && canMoveNow) {
    //     focusRegenCooldown = 3;
    // }

    if (didTrigger && didTransition) {
        hitStun = 0;
        if (pLastTrigger->advanceCombo) {
            AdvanceScalingTriggerID();
            appliedScaling = false;
        }
    }

    // if we need landing adjust/etc during hitStop, need this updated now
    DoStatusKey();
    // if we're just clamping position from landingAdjust in the same script (like air reset),
    // don't start landing now, it'll start on the next frame worth of physics normally
    WorldPhysics(true, false, didTransition);

    couldMove = canMoveNow;
    lastBGPlaceX = bgOffsetX;
    lastDirection = direction;
    wasIgnoreHitStop = ignoreHitStop;

    forcedTrigger = ActionRef(0, 0);

    return true;
}

void Guy::AdvanceScalingTriggerID()
{
    Guy *pStart = this;
    if (isProjectile && pParent) {
        pStart = pParent;
    }
    int maxTeamScalingTriggerID = pStart->scalingTriggerID;
    for (Guy *pMinion : pStart->getMinions()) {
        if (pMinion->scalingTriggerID > maxTeamScalingTriggerID) {
            maxTeamScalingTriggerID = pMinion->scalingTriggerID;
        }
    }
    scalingTriggerID = maxTeamScalingTriggerID + 1;

    perfectScaling = false;
}

void Guy::NextAction(bool didTrigger, bool didBranch, bool bElide)
{
    if ( nextAction != -1 )
    {
        ProjectileData *oldProjData = pCurrentAction ? pCurrentAction->pProjectileData : nullptr;

        if (currentAction != nextAction) {
            prevAction = currentAction;
            currentAction = nextAction;
            std::string prefix = "current action ";
            if (bElide) prefix = "nvm! " + prefix;
            log (logTransitions, prefix + std::to_string(currentAction));

            if (styleInstallFrames && !countingDownInstall) {
                // start counting down on wakeup after install super?
                countingDownInstall = true;
            }
        }

        if (nextActionOpponentAction) {
            opponentAction = true;
        } else {
            opponentAction = false;
        }

        if (didBranch) {
            // kinda crazy, but do EventKey for the bumped branch frame before the transition
            // steering moves will apply twice, on purpose. is it the same for triggers? :thonk:
            DoEventKey(pCurrentAction, currentFrame);
            DoWorldKey(); // sometimes we need to undo world before leaving action
        }

        // if we transition after landing frame, reset action restriction
        if (actionDisabledFrames && actionDisabledFrames < 3 && resetActionDisabledFramesOnTransition) {
            log(logTriggers, "resetting action disabled frames");
            actionDisabledFrames = 0;
            resetActionDisabledFramesOnTransition = false;
        }

        currentFrame = nextActionFrame != -1 ? nextActionFrame : 0;
        actionSpeed = Fixed(1);
        actionInitialFrame = -1;
        currentFrameFrac = Fixed(currentFrame);

        if (!nextActionOpponentAction) {
            locked = false;
        }
        nextActionOpponentAction = false;

        nextAction = -1;
        nextActionFrame = -1;

        deniedLastBranch = true;

        UpdateActionData();

        if (pCurrentAction && currentFrame >= pCurrentAction->actionFrameDuration) {
            currentFrame = pCurrentAction->actionFrameDuration - 1;
            currentFrameFrac = Fixed(currentFrame);
        }

        int inheritFlags = pCurrentAction ? pCurrentAction->inheritKindFlag : 0;

        bool inheritX = (inheritFlags & (1<<0));
        bool inheritY = (inheritFlags & (1<<1));

        // todo what in the FUCK is going on here? viper thunder followup doesn't
        // show inherit y place even though the placekeys really seem to want that?
        // is there some kinda implicit inherit here?? possible omega hack
        if (pCurrentAction && pCurrentAction->placeKeys.size()) {
            for (auto &placeKey : pCurrentAction->placeKeys) {
                // if (placeKey.axis == 0) {
                //     inheritX = true;
                // }
                if (placeKey.axis == 1) {
                    inheritY = true;
                }
            }
        }

        if (!inheritX && !keepPlace) {
            posX = posX + (posOffsetX * direction);
            posOffsetX = Fixed(0);
        } else {
            noPlaceXNextFrame = true;
        }
        if (!inheritY && !keepPlace) {
            posY = posY + posOffsetY;
            posOffsetY = Fixed(0);
        } else {
            noPlaceYNextFrame = true;
        }

        ignorePlace = false;
        setPlaceX = false;
        setPlaceY = false;

        bool inheritHitID = pCurrentAction ? pCurrentAction->inheritHitID : false;
        // see eg. 2MP into light crusher - light crusher has inherit hitID true..
        // assuming it's supposed to be for branches only
        if (!didBranch) {
            inheritHitID = false;
            innerDirection = direction;
        }

        if (!inheritHitID) {
            canHitID = 0;
        }

        // only reset on doing a trigger - skull diver trigger is on hit, but the hit
        // happens on a prior script, and it doesn't have inherit HitInfo, so it's not that
        // todo SPA_HEADPRESS_P_OD_HIT(2) has both inherit hitinfo and a touch branch, check what that's about
        if (!didBranch) {
            hitThisMove = false;
            hitIDsThisMove = 0;
            touchedIDsThisMove = 0;
            hitCounterThisMove = false;
            hitPunishCounterThisMove = false;
            hasBeenBlockedThisMove = false;
            hasBeenParriedThisMove = false;
            hasBeenPerfectParriedThisMove = false;
            hitArmorThisMove = false;
            hitAtemiThisMove = false;

            if (!didTrigger || (pLastTrigger->flags & (1ULL << 36 | 1ULL << 37)) != (1ULL << 36 | 1ULL << 37)) {
                lastHitCounter = false;
                lastHitPunishCounter = false;
            }

            currentArmor = nullptr; // uhhh
        }

        uniqueOpsAppliedMask = 0;

        if (cancelInheritVelX != Fixed(0) || cancelInheritVelY != Fixed(0) ||
            cancelInheritAccelX != Fixed(0) || cancelInheritAccelY != Fixed(0)) {
            velocityX = velocityX * cancelInheritVelX;
            velocityY = velocityY * cancelInheritVelY;
            accelX = accelX * cancelInheritAccelX;
            accelY = accelY * cancelInheritAccelY;
            noAccelNextFrame = true; // see kim TP into normal..
            // not sure if we should pick and choose here, assume the steer-driven one wins for now
        } else if (!hitStun || blocking) {
            // should this use airborne status from previous or new action? currently previous
            if (isDrive || getAirborne() || isProjectile || didBranch) {
                if (pCurrentAction) {
                    accelX = accelX * pCurrentAction->inheritAccelX;
                    accelY = accelY * pCurrentAction->inheritAccelY;
                    Fixed inheritVelXRatio = pCurrentAction->inheritVelX;
                    velocityX = inheritVelXRatio * velocityX;
                    if (velocityX != Fixed(0) && inheritVelXRatio.data & 1) {
                        velocityX.data |= 1;
                    }
                    velocityY = velocityY * pCurrentAction->inheritVelY;
                }
            } else {
                accelX = Fixed(0);
                accelY = Fixed(0);
                velocityX = Fixed(0);
                velocityY = Fixed(0);
            }
        }

        if (didTrigger || forceCancelAccel) {
            if (cancelAccelX != Fixed(0)) {
                accelX = cancelAccelX;
            }
            if (cancelAccelY != Fixed(0)) {
                accelY = cancelAccelY;
            }
            if (cancelVelocityX != Fixed(0)) {
                velocityX = cancelVelocityX;
            }
            if (cancelVelocityY != Fixed(0)) {
                velocityY = cancelVelocityY;
            }
        }
        cancelAccelX = Fixed(0);
        cancelAccelY = Fixed(0);
        cancelVelocityX = Fixed(0);
        cancelVelocityY = Fixed(0);
        forceCancelAccel = false;

        if (isDrive && wasDrive) {
            isDrive = false;
        }

        if (isProjectile) {
            ProjectileData *newProjData = pCurrentAction ? pCurrentAction->pProjectileData : nullptr;
            if (oldProjData != newProjData) {
                projDataInitialized = false;
            }
        }

        // some projectiles go away on any transition
        for (auto &minion : getMinions()) {
            if (minion->isProjectile && minion->pCurrentAction && minion->pCurrentAction->pProjectileData && minion->pCurrentAction->pProjectileData->flags & (1<<12)) {
                minion->die = true;
            }
        }

        if (!didBranch || !keepPlace) {
            forcedPoseStatus = 0;
        }
        keepPlace = false;
        actionStatus = 0;
        jumpStatus = 0;
        landingAdjust = 0;
        if (getPosY() < Fixed(0)) {
            posY = Fixed(0);
            posOffsetX = Fixed(0);
        }
        DoStatusKey();
    }
}

void Guy::DoSwitchKey(void)
{
    if (!pCurrentAction) {
        return;
    }

    for (auto& switchKey : pCurrentAction->switchKeys)
    {
        if (switchKey.startFrame > currentFrame || switchKey.endFrame <= currentFrame) {
            continue;
        }

        // only in ExtSwitchKey
        int validStyles = switchKey.validStyle;
        if ( validStyles != 0 && !(validStyles & (1 << styleInstall)) ) {
            continue;
        }

        int flag = switchKey.systemFlag;

        if (flag & 0x80000000) {
            inputIgnoresOpponentDirection = true;
        }
        if (flag & 0x40000000) {
            canBlock = true;
        }
        if (flag & 0x10000000) {
            ignoreCornerPushback = true;
        }
        if (flag & 0x20000000) {
            noWallJump = true;
        }
        if (flag & 0x8000000) {
            isDrive = true;
            if (pOpponent && !pOpponent->driveScaling &&
                (pOpponent->currentScaling || pOpponent->wallSplatScaling || pOpponent->wallSlamScaling)) {
                pOpponent->driveScaling = true;
            }
        }
        if (flag & 0x800000) {
            punishCounterState = true;
        }
        if (flag & 0x400000) {
            forceKnockDownState = true;
        }
        if (flag & 0x80000) {
            ignoreBodyPush = true;
        }
        if (flag & 0x2000000) {
            noAutoTurn = true;
        }
        if (flag & 0x800) {
            getBehind = true;
        }
        if (flag & 0x40) {
            ignoreScreenPush = true;
        }
        if (flag & 0x20) {
            bodyPushIntangible = true;
        }
        if (flag & 0x8) {
            ignoreHitStop = true;
        }
        if (flag & 0x2) {
            counterState = true;
        }
        if (flag & 0x1) {
            throwTechable = true;
        }

        int operation = switchKey.operationFlag;

        if (operation & 1) {
            landingFlag = true;
            if (currentFrame == switchKey.endFrame - 1) {
                log (logTransitions, "force landing op");
                forceLanding = true;
            }
        }
    }
}

void Guy::DoStatusKey(bool doSideOp)
{
    if (!pCurrentAction) {
        return;
    }

    for (auto& statusKey : pCurrentAction->statusKeys)
    {
        if (statusKey.landingAdjust < 0 && statusKey.endFrame == currentFrame) {
            landingAdjust = 0;
            if (airborne && getPosY() <= Fixed(0) && velocityY == Fixed(0)) {
                airborne = false;
            }
        }

        if (statusKey.startFrame > currentFrame || statusKey.endFrame <= currentFrame) {
            continue;
        }

        landingAdjust = statusKey.landingAdjust;

        if (getPosY() > landingAdjust) {
            airborne = true;
        }
        if (statusKey.poseStatus) {
            forcedPoseStatus = statusKey.poseStatus;
            if (forcedPoseStatus != 2) {
                crouching = false;
            }
        }
        actionStatus = statusKey.actionStatus;
        jumpStatus = statusKey.jumpStatus;

        if (doSideOp) {
            switch (statusKey.side) {
                default:
                    log (logUnknowns, "unknown side op " + std::to_string(statusKey.side));
                    break;
                case 0:
                    break;
                case 1:
                    if (needsTurnaround()) {
                        switchDirection();
                    }
                    break;
                case 2:
                    if (needsTurnaround(Fixed(0), innerDirection)) {
                        switchInnerDirection();
                    }
                    break;
                case 3:
                    switchDirection();
                    break;
                case 4:
                    innerDirection = direction * Fixed(-1);
                    break;
                case 5:
                    if (pOpponent && direction != pOpponent->direction) {
                        switchDirection();
                    }
                    break;
                case 6:
                    if (pOpponent && innerDirection != pOpponent->direction) {
                        switchInnerDirection();
                    }
                    break;
                case 8:
                    if (pOpponent && innerDirection == pOpponent->direction) {
                        switchInnerDirection();
                    }
                    break;
                case 9:
                    if (direction != 1) {
                        switchDirection();
                    }
                    break;
                case 10:
                    if (direction != -1) {
                        switchDirection();
                    }
                    break;
                case 11:
                    if (pParent && direction != pParent->direction) {
                        switchDirection();
                    }
                    break;
            }
        }
    }
}

void Guy::DoSteerKey(void)
{
    if (!pCurrentAction) {
        return;
    }

    for (auto& steerKey : pCurrentAction->steerKeys)
    {
        if (steerKey.startFrame > currentFrame || steerKey.endFrame <= currentFrame) {
            continue;
        }

        if (steerKey.isDrive && !wasDrive) {
            continue;
        }

        int operationType = steerKey.operationType;
        int valueType = steerKey.valueType;
        Fixed fixValue = steerKey.fixValue;
        Fixed targetOffsetX = steerKey.targetOffsetX;
        Fixed targetOffsetY = steerKey.targetOffsetY;
        int shotCategory = steerKey.shotCategory;
        int targetType = steerKey.targetType;
        int calcValueFrame = steerKey.calcValueFrame;
        int multiValueType = steerKey.multiValueType;
        int param = steerKey.param;

        switch (operationType) {
            case 1:
            case 2:
            case 3:
            case 4:
            case 5:
                switch (valueType) {
                    case 0: DoSteerKeyOperation(velocityX, fixValue,operationType); break;
                    case 1: DoSteerKeyOperation(velocityY, fixValue,operationType); break;
                    case 3: DoSteerKeyOperation(accelX, fixValue,operationType); break;
                    case 4: DoSteerKeyOperation(accelY, fixValue,operationType); break;
                }
                break;
            case 9:
                switch (valueType) {
                    case 0: if (velocityX < fixValue) { velocityX = fixValue; accelX = Fixed(0); } break;
                    case 1: if (velocityY < fixValue) { velocityY = fixValue; accelY = Fixed(0); } break;
                    case 3: if (accelX < fixValue) accelX = fixValue; break;
                    case 4: if (accelY < fixValue) accelY = fixValue; break;
                }
                break;
            case 10:
                switch (valueType) {
                    case 0: if (velocityX > fixValue) { velocityX = fixValue; accelX = Fixed(0); } break;
                    case 1: if (velocityY > fixValue) { velocityY = fixValue; accelY = Fixed(0); } break;
                    case 3: if (accelX > fixValue) accelX = fixValue; break;
                    case 4: if (accelY > fixValue) accelY = fixValue; break;
                }
                break;
            case 11:
                ignoreSteerTypes |= 1 << valueType;
                break;
            case 12:
                // set on cancel from current action
                // guessing there's also one to add on cancel too? not sure
                operationType = 1;
                switch (valueType) {
                    case 0: DoSteerKeyOperation(cancelVelocityX, fixValue,operationType); break;
                    case 1: DoSteerKeyOperation(cancelVelocityY, fixValue,operationType); break;
                    case 3: DoSteerKeyOperation(cancelAccelX, fixValue,operationType); break;
                    case 4: DoSteerKeyOperation(cancelAccelY, fixValue,operationType); break;
                }
                break;
            case 13:
                // set teleport/home target
                {
                    Guy *pGuy = nullptr;
                    if (targetType == 0) {
                        pGuy = this;
                    } else if (targetType == 1) {
                        pGuy = pParent;
                    } else if (targetType == 4) {
                        // todo supposed to be nearest matching projectile?
                        for ( auto minion : dc.minions ) {
                            if (minion->limitShotCategory < 0) {
                                continue;
                            }
                            if (shotCategory & (1 << minion->limitShotCategory)) {
                                pGuy = minion;
                                break;
                            }
                        }
                    } else if (targetType == 2 || targetType == 5 || targetType == 6 || targetType == 14) {
                        // to opponent (5 is hit target, 6 is grab target)
                        // todo 14 is middle of opponent's collision box?
                        pGuy = pOpponent;
                    }
                    if (pGuy) {
                        homeTargetX = pGuy->getPosX() + (targetOffsetX * direction);
                        homeTargetX = getPosX() - homeTargetX;
                        homeTargetY = pGuy->getPosY() + targetOffsetY;
                        homeTargetY = getPosY() - homeTargetY;
                    } else if (targetType == 13 || targetType == 7) {
                        homeTargetY = targetOffsetY;
                        if (targetOffsetX != Fixed(0)) {
                            log(logUnknowns, "need to handle X coordinate for absolute home target");
                        }
                    } else {
                        log(logUnknowns, "unknown/not found set teleport/home target type " + std::to_string(targetType));
                    }
                    homeTargetType = targetType;
                    homeTargetFrame = currentFrame;

                    if (param != 0) {
                        log(logUnknowns, "unknown param in set home target " + std::to_string(param));
                    }
                }
                break;
            case 15:
                // teleport/lerp position
                if (calcValueFrame == 0) {
                    calcValueFrame = 1;
                }
                if (homeTargetType == 13 || homeTargetType == 7) {
                    if (multiValueType & 8) {
                        // backsolve for acceleration over time
                        int firstFrameTerm = calcValueFrame - (currentFrame - homeTargetFrame);
                        accelY = Fixed(-2) * (getPosY() + velocityY * Fixed(firstFrameTerm) - homeTargetY) / Fixed(calcValueFrame * calcValueFrame);
                    } else {
                        // no accel?
                        if (multiValueType & 2) {
                            velocityY = (homeTargetY - getPosY()) / Fixed(calcValueFrame);
                        }
                    }
                } else {
                    if (multiValueType & 1) {
                        velocityX = -(homeTargetX) / Fixed(calcValueFrame) * direction;
                    }
                    if (multiValueType & 2) {
                        velocityY = -(homeTargetY) / Fixed(calcValueFrame);
                    }
                }
                break;
            case 16:
                // set cancel inherit %
                // there's some weirdness here - kim setting 1 then 9 undoes velX in-game
                // this will work in practice, but there's some subtle bug to maybe match
                if (multiValueType & 1) {
                    cancelInheritVelX = fixValue;
                }
                if (multiValueType & 2) {
                    cancelInheritVelY = fixValue;
                }
                if (multiValueType & 8) {
                    cancelInheritAccelX = fixValue;
                }
                if (multiValueType & 16) {
                    cancelInheritAccelY = fixValue;
                }
                break;
            default:
                log(logUnknowns, "unknown steer keyoperation " + std::to_string(operationType));
                break;
        }
    }
}

void Guy::DoWorldKey(void)
{
    if (!pCurrentAction) {
        return;
    }

    for (auto& worldKey : pCurrentAction->worldKeys)
    {
        if (worldKey.startFrame > currentFrame || worldKey.endFrame <= currentFrame) {
            continue;
        }

        int type = worldKey.type;

        switch (type) {
            case 1:
                pSim->lastFreezeType = type;
                superAnimation = true;
                if (pOpponent) {
                    pOpponent->superFreeze = true;
                    setFocusRegenCooldown(90 + 1 + 1); // one for the unfreeze frame
                    otherGuyLog(pOpponent, logResources, "regen cooldown " + std::to_string(pOpponent->focusRegenCooldown) + " (worldkey)");
                }
                focusRegenCooldown = 0;
                focusRegenCooldownFrozen = false;
                focusRegenCooldownTicking = false;
                if (!(worldKey.flags & 4)) {
                    // do a normal warudo as well if that flag isnt there?
                    if (pOpponent) {
                        pOpponent->tokiYoTomare();
                    }
                    tokiYoTomare(0, true);
                }
                break;
            case 0:
                pSim->lastFreezeType = type;
                // type 1 is sa3 vs normal? why does that matter?
                // todo is timer timer deduction?
                if (pOpponent) {
                    pOpponent->tokiYoTomare();
                }
                tokiYoTomare(0, true);
                break;
            case 3:
                pSim->lastFreezeType = type;
                // freeze for n frames according to timer?
                if (worldKey.timer > 0) {
                    if (pOpponent) {
                        pOpponent->tokiYoTomare(worldKey.timer);
                    }
                    tokiYoTomare(worldKey.timer);
                } else {
                    log(logUnknowns, "worldkey 3 but not positive timer?");
                }
                break;
            case 5:
                // resume
                if (superAnimation) {
                    superAnimation = false;
                }
                if (pOpponent) {
                    if (pOpponent->superFreeze) {
                        pOpponent->superDefrost = true;
                    }
                    if (pOpponent->warudo) {
                        pOpponent->tokiWaUgokidasu = true;
                        pOpponent->DoWorldKey();
                    }
                    for ( auto minion : pOpponent->dc.minions ) {
                        if (minion->warudo) {
                            minion->tokiWaUgokidasu = true;
                            minion->DoWorldKey();
                        }
                    }
                }
                for ( auto minion : dc.minions ) {
                    if (minion->warudo) {
                        minion->tokiWaUgokidasu = true;
                        minion->DoWorldKey();
                    }
                }
                break;
            default:
                log(logUnknowns, "unknown worldkey type " + std::to_string(type));
                break;
        }
    }
}

void Guy::DoLockKey(void)
{
    if (!pCurrentAction) {
        return;
    }

    for (auto& lockKey : pCurrentAction->lockKeys)
    {
        if (lockKey.startFrame > currentFrame || lockKey.endFrame <= currentFrame) {
            continue;
        }

        int type = lockKey.type;
        int param01 = lockKey.param01;

        if (type == 1) {
            if (pOpponent) {
                pOpponent->nextAction = param01;
                pOpponent->nextActionFrame = lockKey.param02;
                pOpponent->nextActionOpponentAction = true;
                pOpponent->setAttacker(this);
                pOpponent->throwRelease = 0;
                pOpponent->hitStun = 50000;
                //pOpponent->juggleCounter = 0;
                pOpponent->resetHitStunOnLand = false;
                pOpponent->knockDown = false;
                if (lockKey.param03 == 1) {
                    // todo make a set of mutually exclusive scratch variables
                    // for now use anything existing to not bloat the size up
                    //log(logErrors, "saving super lock position " + std::to_string(getPosX().f()))
                    groundBounceVelX = getPosX();
                    //groundBounceVelY = getPosY();
                    posX = Fixed(0);
                    posY = Fixed(0);
                    airborne = false;

                    superLock = true;
                }
                if (!pOpponent->locked) {
                    // only snap position if this isn't a followup lock
                    if (pOpponent->grabAdjust) {
                        pOpponent->direction = direction;
                        pOpponent->innerDirection = direction;
                        pOpponent->posX = getPosX();
                        pOpponent->posY = getPosY();
                        pOpponent->posOffsetX = Fixed(0);
                        pOpponent->posOffsetY = Fixed(0);
                        pOpponent->bgOffsetX = Fixed(0);
                        pOpponent->airborne = airborne;
                    }
                }
                pOpponent->velocityX = Fixed(0);
                pOpponent->velocityY = Fixed(0);
                pOpponent->accelX = Fixed(0);
                pOpponent->accelY = Fixed(0);
                if (pOpponent->warudo) {
                    // this seems like a workaround for cancelled guile crossfire
                    // todo figure out if it's supposed to honor the timer instead
                    pOpponent->tokiWaUgokidasu = true;
                }
                // likewise, make sure the transition actually happens in the next line
                pOpponent->hitStop = 0;
                // for transition
                pOpponent->AdvanceFrame(false);
                if (!pOpponent->locked) {
                    // for placekey/etc
                    pOpponent->RunFrame(false);
                }
                pOpponent->locked = true;
                // our position + their placekey might be in a wall
                pOpponent->WorldPhysics();
                if (boneOffsetActive) {
                    WorldPhysics();
                }
            }
        } else if (type == 2) {
            // apply hit DT param 02 after RunFrame, since we dont know if other guy RunFrame
            // has run or not yet and it introduces ordering issues
            if (pendingUnlockHit) {
                log(logErrors, "weird!");
            }
            pendingUnlockHit = lockKey.param02;
            HitEntry *pEntry = &pCharData->hitByID[lockKey.param02]->common[0];
            pOpponent->throwRelease = pEntry->throwRelease;
            if (pEntry->throwRelease == 3) {
                // pOpponent->ApplyHitEffectOnResources(pEntry, this, true, false);
                // pOpponent->ApplyHitEffect(pEntry, this, true, false, false, false);
                // // clamp
                // pOpponent->setFocus(pOpponent->focus);
                // pOpponent->setGauge(pOpponent->gauge);
                // if (isProjectile && pParent) {
                //     pParent->setFocus(pParent->focus);
                //     pParent->setGauge(pParent->gauge);
                // } else {
                //     setFocus(focus);
                //     setGauge(gauge);
                // }
                // otherGuyLog(pOpponent, pOpponent->logHits, "lock hit dt " + std::to_string(pendingUnlockHit) + " dmgType " + std::to_string(pEntry->dmgType) + " moveType " + std::to_string(pEntry->moveType));
                // pOpponent->locked = false;
                // pendingUnlockHit = 0;

                pOpponent->posX = pOpponent->posX + (pOpponent->posOffsetX * pOpponent->direction);
                pOpponent->posOffsetX = Fixed(0);
                pOpponent->bgOffsetX = Fixed(0);
                //pOpponent->ignorePlace = true;
            }
        }
    }
}

void Guy::DoPlaceKey(void)
{
    if (!pCurrentAction) {
        return;
    }

    bool setNormalXThisFrame = false;
    bool setNormalYThisFrame = false;
    bool setBGXThisFrame = false;
    bool setBGYThisFrame = false;

    boneOffsetX = Fixed(0);
    boneOffsetActive = false;

    bgOffsetX = Fixed(0);
    cosmeticPlaceActive = false;

    for (auto& placeKey : pCurrentAction->placeKeys)
    {
        if (placeKey.startFrame > currentFrame || placeKey.endFrame <= currentFrame) {
            continue;
        }

        if (placeKey.bone) {
            if (placeKey.axis == 0 && placeKey.posList.size()) {
                Fixed boneOffset = Fixed(0);
                for (auto& pos : placeKey.posList) {
                    boneOffset = pos.offset;
                    if (pos.frame == currentFrame - placeKey.startFrame) {
                        break;
                    }
                }
                boneOffsetX += boneOffset;
                boneOffsetActive = true;
            }
            continue;
        }

        // seems like we stop obeying palcekey after a nage hit?
        if (nageKnockdown) {
            break;
        }
        if (ignorePlace) {
            break;
        }

        Fixed offsetMatch = Fixed(0);
        int flag = placeKey.optionFlag;
        // todo there's a bunch of other flags
        bool cosmeticOffset = flag & 1;
        Fixed ratio = placeKey.ratio;

        if (cosmeticOffset) {
            if (placeKey.axis == 0) {
                cosmeticPlaceActive = true;
            }
            continue;
        }

        bool *setXThisFrame = placeKey.bgOnly ? &setBGXThisFrame : &setNormalXThisFrame;
        bool *setYThisFrame = placeKey.bgOnly ? &setBGYThisFrame : &setNormalYThisFrame;
        Fixed *offsetX = placeKey.bgOnly ? &bgOffsetX : &posOffsetX;
        Fixed *offsetY = &posOffsetY;

        for (auto& pos : placeKey.posList) {
            int keyStartFrame = placeKey.startFrame;
            if (pos.frame == currentFrame - keyStartFrame) {
                offsetMatch = pos.offset;
                // // do we need to disambiguate which axis doesn't push? that'd be annoying
                // // is vertical pushback even a thing
                // if (curPlaceKeyDoesNotPush) {
                //     offsetDoesNotPush = true;
                // }
                break;
            }
            offsetMatch = pos.offset;
        }

        offsetMatch *= ratio;
        if (offsetMatch == Fixed(0) && !placeKey.bgOnly && !setPlaceX && !setPlaceY) {
            continue;
        }

        if (placeKey.axis == 0) {
            if (*setXThisFrame) {
                *offsetX += offsetMatch;
            } else {
                *offsetX = offsetMatch;
            }
            if (!placeKey.bgOnly) {
                setPlaceX = true;
            }
            *setXThisFrame = true;
        } else if (placeKey.axis == 1) {
            if (*setYThisFrame) {
                *offsetY += offsetMatch;
            } else {
                *offsetY = offsetMatch;
            }
            if (!placeKey.bgOnly) {
                setPlaceY = true;
            }
            *setYThisFrame = true;
        }
    }
}

void Guy::DoEventKey(Action *pAction, int frameID, Fixed prevPosOffset)
{
    if (!pAction) {
        return;
    }

    for (auto& eventKey : pAction->eventKeys)
    {
        if (eventKey.startFrame > frameID || eventKey.endFrame <= frameID) {
            continue;
        }

        int validStyles = eventKey.validStyle;
        if ( validStyles != 0 && !(validStyles & (1 << styleInstall)) ) {
            continue;
        }

        int eventType = eventKey.type;
        int eventID = eventKey.id;
        int64_t param1 = eventKey.param01;
        int64_t param2 = eventKey.param02;
        int64_t param3 = eventKey.param03;
        int64_t param4 = eventKey.param04;
        int64_t param5 = eventKey.param05;

        switch (eventType)
        {
            case 0:
                    switch (eventID) {
                        case 3:
                        case 4:
                        case 5:
                        {
                            Fixed posOffset = Fixed((int)param1);
                            Guy *pOffsetGuy = nullptr;

                            if (eventID == 3) {
                                pOffsetGuy = this;
                            }
                            if (eventID == 4) {
                                pOffsetGuy = pParent;
                            }
                            if (eventID == 5) {
                                pOffsetGuy = pOpponent;
                            }
                            if (pOffsetGuy) {
                                posX = pOffsetGuy->getPosX() + posOffset * direction;
                                teleported = true;
                            } else {
                                log(logErrors, "offset broken");
                            }
                            if (param2 || param3 || param4 || param5 ) {
                                log(logUnknowns, "unknown offset param");
                            }
                            break;
                        }
                        case 10:
                        {
                            if (superLock) {
                                //log(logErrors, "was super lock");
                                posX = groundBounceVelX;
                                if (param1 == 1) {
                                    posX = posX - prevPosOffset * direction;
                                } else if (param1 != 2) {
                                    posX = posX - posOffsetX * direction;
                                }
                                if (param1 == 3) {
                                    Fixed lockOffset;
                                    lockOffset.data = param2;
                                    posX = posX + lockOffset * direction;
                                }
                                lastPosX = getPosX(); // todo should something else make it ignore screen push?
                                //posY = groundBounceVelY;
                                if (pOpponent && pOpponent->locked) {
                                    pOpponent->posX = posX;
                                    pOpponent->DoPlaceKey();
                                    Fixed distance = pOpponent->getPosX() - getPosX();
                                    Fixed maxDistance = maxPlayerDistance * Fixed(2);
                                    if (distance > maxDistance || distance < -maxDistance) {
                                        pOpponent->posX = getPosX() + (distance > Fixed(0) ? maxDistance : -maxDistance);
                                        pOpponent->posOffsetX = Fixed(0);
                                        pOpponent->ignorePlace = true;
                                        pOpponent->screenSplat = true;
                                    }
                                    if (pOpponent->throwRelease != 1) {
                                        Fixed overshoot = Fixed(0);
                                        if (pOpponent->getPosX() > wallDistance) overshoot = pOpponent->getPosX() - wallDistance;
                                        if (pOpponent->getPosX() < -wallDistance) overshoot = pOpponent->getPosX() + wallDistance;
                                        posX -= overshoot;
                                        lastPosX = getPosX();
                                        pOpponent->posX -= overshoot;
                                    }
                                    pOpponent->lastPosX = pOpponent->getPosX();
                                    //pOpponent->posY = posY;
                                }
                                groundBounceVelX = Fixed(0);
                                //groundBounceVelY = Fixed(0);

                                superLock = false;
                            }
                            break;
                        }
                        case 49:
                        {
                            Fixed steerForward;
                            steerForward.data = param2;
                            Fixed steerBackward;
                            steerBackward.data = param3;

                            if (currentInput & FORWARD) {
                                posX += steerForward * direction;
                            } else if (currentInput & BACK) {
                                posX += steerBackward * direction;
                            }
                            if (param1 != 0) {
                                // todo there's rightward and upward/etc too
                                log(logUnknowns, "unimplemented move steer direction");
                            }
                            break;
                        }
                        default:
                            log(logUnknowns, "unknown owner event id " + std::to_string(eventID));
                            break;
                    }
                    break;
                case 1:
                    switch (eventID) {
                        case 22:
                            if (pOpponent) {
                                // todo figure out which slot it is for real
                                pOpponent->pendingUnlockHit = param1;
                                HitEntry *pEntry = &pOpponent->pCharData->hitByID[param1]->common[0];
                                if (pEntry) {
                                    throwRelease = pEntry->throwRelease;
                                }
                            }
                            break;
                        default:
                            log(logUnknowns, "unknown system event, id " + std::to_string(eventID));
                            break;
                    }
                    break;
                case 2:
                    switch (eventID) {
                        case 26: // style change
                            if (param1 == 0) {
                                ChangeStyle(param2);
                            } else if (param1 == 1) {
                                ChangeStyle(styleInstall + param2);
                            } else {
                                log(logUnknowns, "unknown operator in chara event style change");
                            }
                            if (param3 == 1) {
                                styleInstallFrames = param4;
                            }
                            break;
                        case 37:
                            chainComboMask = 0;
                            break;
                        case 41: // air action counter
                            if (param1 == 0) {
                                airActionCounter = param2;
                            } else if (param1 == 1) {
                                airActionCounter += param2;
                            } else {
                                log(logUnknowns, "unknown operator in chara event air action counter");
                            }
                            if (airActionCounter < 0) {
                                airActionCounter = 0;
                            }
                            break;
                        case 50: // style install timer
                            if (param1 == 0) {
                                styleInstallFrames = param2;
                            } else if (param1 == 1) {
                                styleInstallFrames += param2;
                            } else {
                                log(logUnknowns, "unknown operator in chara event style install timer");
                            }
                            break;
                        case 52: // bomb?
                            // used by ex crusher bombed scripts but unclear what it does
                            // if (pOpponent) {
                            //     pOpponent->debuffTimer = 0;
                            // }
                            break;
                        default:
                            log(logUnknowns, "unknown chara event id " + std::to_string(eventID));
                            break;
                        case 36:
                            if (param1 == 2) {
                                if (!infiniteGauge) {
                                    setGauge(gauge + param2);
                                }
                                if (param2 < 0 && uniqueID == 0) {
                                    pSim->comboProbe.gaugeSpend += -param2;
                                }
                            } else if (param1 == 4) {
                                setFocus(focus + param2);
                                if (param2 < 0 && uniqueID == 0) {
                                    pSim->comboProbe.focusSpend += -param2;
                                }
                                log(logResources, "focus " + std::to_string(param2) + " (eventkey), total " + std::to_string(focus));
                                if (param2 < 0 && (!parrying || !successfulParry)) {
                                    // same as spending bar on od move
                                    if (!setFocusRegenCooldown(parrying?240:120)) {
                                        //focusRegenCooldown--;
                                    }
                                    focusRegenCooldownFrozen = true;
                                    log(logResources, "regen cooldown " + std::to_string(focusRegenCooldown) + " (eventkey, frozen)");
                                }
                            }
                            break;
                    }
                    break;
                case 7:
                    switch (eventID) {
                        case 60: // unique param
                            if (param3 == 0) {
                                uniqueParam[param2] = param4;
                            } else if (param3 == 1) { 
                                uniqueParam[param2] += param4;
                                // param5 appears to be the limit
                                if (param4 > 0 && uniqueParam[param2] > param5) {
                                    uniqueParam[param2] = param5;
                                }
                                if (param4 < 0 && uniqueParam[param2] < param5) {
                                    uniqueParam[param2] = param5;
                                }
                            } else {
                                log(logUnknowns, "unknown operator in chara event unique param");
                            }
                            break;
                        case 62: // unique timer
                            if (param3 == 0) { // set??
                                uniqueTimer = true;
                                uniqueTimerCount = param4;
                            } else {
                                log(logUnknowns, "unknown operator in chara event unique timer");
                            }
                            break;
                        default:
                            log(logUnknowns, "unknown unique event id " + std::to_string(eventID));
                            break;
                    }
                    break;
                case 8:
                    switch (eventID) {
                        case 76: // something rendering related?
                            break;
                        default:
                            log(logUnknowns, "unhandled shot event id " + std::to_string(eventID));
                            break;
                    }
                case 11: // commentary
                case 5: // camera
                    break;
                default:
                    log(logUnknowns, "unhandled event, type " + std::to_string(eventType) + " id " + std::to_string(eventID));
                    break;
        }
    }
}

void Guy::DoShotKey(Action *pAction, int frameID, bool preHit)
{
    if (!pAction) {
        return;
    }

    for (auto& shotKey : pAction->shotKeys)
    {
        if (shotKey.startFrame > frameID || shotKey.endFrame <= frameID) {
            continue;
        }

        if (shotKey.validStyle != 0 && !(shotKey.validStyle & (1 << styleInstall))) {
            continue;
        }

        if (shotKey.operation == 2) {
            if (shotKey.actionId == currentAction && isProjectile) {
                die = true;
            }
            for (auto & minion : getMinions()) {
                if (shotKey.actionId == minion->currentAction) {
                    minion->die = true;
                }
            }
        } else if (shotKey.operation == 1) {
            // todo do we need to match by action id here or just blast everything?
            for (auto & shot : getMinions()) {
                shot->die = true;
            }
        } else {
            Fixed posOffsetX = shotKey.posOffsetX * direction;
            Fixed posOffsetY = shotKey.posOffsetY;

            bool spawnInBounds = false;
            if (shotKey.flags & 2) {
                spawnInBounds = true;
            }
            if (shotKey.flags & ~(2|4|16)) {
                log(logUnknowns, "unknown shotkey flag " + std::to_string(shotKey.flags));
            }

            // spawn new guy
            Guy *pNewGuy = new Guy(*this, posOffsetX, posOffsetY, shotKey.actionId, shotKey.styleIdx, true);
            pNewGuy->setLogTransitions(simController.viewerLogTransitions);
            pNewGuy->setLogTriggers(simController.viewerLogTriggers);
            pNewGuy->setLogUnknowns(simController.viewerLogUnknowns);
            pNewGuy->setLogHits(simController.viewerLogHits);
            pNewGuy->setLogBranches(simController.viewerLogBranches);
            pNewGuy->setLogResources(simController.viewerLogResources);
            if (pParent && !(shotKey.flags & 4) && !pParent->tokiWaUgokidasu) {
                pNewGuy->pendingWarudo = pParent->pendingWarudo;
                pNewGuy->warudo = pParent->warudo;
                pNewGuy->warudoFrames = pParent->warudoFrames;
            }
            if (spawnInBounds) {
                pNewGuy->WorldPhysics(false, true);
            }
            if (shotKey.flags & 16) {
                AdvanceScalingTriggerID();
                pNewGuy->appliedScaling = false;
            }
            // run initial frame on behalf of sim loop here because it wasn't included this frame
            //pNewGuy->DoStatusKey(true);
            pNewGuy->DoBranchKey(true);
            if (pNewGuy->nextAction != -1) {
                pNewGuy->NextAction(false, true, true);
            }
            pNewGuy->RunFrame(true);
            pNewGuy->WorldPhysics();
            if (pOpponent) {
                pNewGuy->Push(pOpponent); // push/clash with other projectiles/etc
            }
            pNewGuy->RunFramePostPush();
            if (pParent) {
                pParent->dc.minions.push_back(pNewGuy);
            } else {
                dc.minions.push_back(pNewGuy);
            }
            if (!preHit) {
                pNewGuy->spawnedPostHit = true;
            }
        }
    }
}

void Guy::DoInstantAction(int actionID)
{
    Action *pInstantAction = FindMove(actionID, styleInstall);
    if (pInstantAction) {
        // only ones i've seen used in those kinds of actions so far
        DoEventKey(pInstantAction, 0);
        DoShotKey(pInstantAction, 0);
    } else {
        log(logErrors, "couldn't find instant action " + std::to_string(actionID));
    }
}

void Guy::ChangeStyle(int newStyleID) {
    if (newStyleID < 0 || (size_t)newStyleID >= pCharData->styles.size()) {
        return;
    }

    // todo exit action from previous style?
    styleInstall = newStyleID;

    StyleData &style = pCharData->styles[newStyleID];
    if (style.hasStartAction) {
        DoInstantAction(style.startActionID);
        if (style.startActionStyle != -1 && style.startActionStyle != newStyleID) {
            styleInstall = style.startActionStyle; // not sure if correct - like jamie's exit action naming a diff style
        }
    }
}

void Guy::ExitStyle() {
    if (styleInstall < 0 || (size_t)styleInstall >= pCharData->styles.size()) {
        return;
    }

    StyleData &style = pCharData->styles[styleInstall];

    if (style.hasExitAction) {
        DoInstantAction(style.exitActionID);
        if (style.exitActionStyle != -1 && style.exitActionStyle != styleInstall) {
            styleInstall = style.exitActionStyle;
        } else {
            styleInstall = style.parentStyleID;
        }
    } else {
        styleInstall = style.parentStyleID;
    }
    if (styleInstall == -1) {
        styleInstall = 0;
    }
}

void Guy::RevokeStyle() {
    if (styleInstall < 0 || (size_t)styleInstall >= pCharData->styles.size()) {
        return;
    }

    StyleData &style = pCharData->styles[styleInstall];

    int oldStyleInstall = styleInstall;
    DoInstantAction(595); // todo standard revoke action? not sure
    if (oldStyleInstall == styleInstall) {
        // if it didn't do anything?
        styleInstall = style.parentStyleID;
    }
    if (styleInstall == -1) {
        styleInstall = 0;
    }
}

void Guy::FixRefs(std::map<int,Guy*> &guysByID) {
    pOpponent.FixRef(guysByID);
    pParent.FixRef(guysByID);
    pAttacker.FixRef(guysByID);

    for (GuyRef & minion : dc.minions) {
        minion.FixRef(guysByID);
    }
}
