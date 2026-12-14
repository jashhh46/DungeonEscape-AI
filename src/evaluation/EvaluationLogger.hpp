#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <map>
#include <set>
#include <string>
#include <system_error>

namespace evaluation
{
    enum class TrialOutcome
    {
        Victory,
        GameOver,
        Interrupted
    };

    struct EnemyMetrics
    {
        std::uint64_t behaviourTreeTicks = 0;
        std::uint64_t behaviourTreeTotalMicroseconds = 0;
        std::uint64_t behaviourTreeMaxMicroseconds = 0;
        std::uint64_t aStarCalls = 0;
        std::uint64_t aStarSuccesses = 0;
        std::uint64_t aStarFailures = 0;
        std::uint64_t attacks = 0;
        std::uint64_t hits = 0;
        std::uint64_t misses = 0;
        std::uint64_t retreats = 0;
        std::uint64_t recoveries = 0;
        std::uint64_t detectionsAcquired = 0;
        std::uint64_t detectionsLost = 0;
        std::uint64_t damageDealt = 0;
        std::uint64_t damageReceived = 0;
    };

    struct TrialCombatMetrics
    {
        std::uint64_t playerAttackAttempts = 0;
        std::uint64_t playerSuccessfulSwings = 0;
        std::uint64_t playerEnemyTargetsHit = 0;
        std::uint64_t playerMissedSwings = 0;
        std::uint64_t playerDamageDealt = 0;
        std::uint64_t playerDamageReceived = 0;
        std::uint64_t enemyAttackAttempts = 0;
        std::uint64_t enemyAttackHits = 0;
        std::uint64_t enemyAttackMisses = 0;
        std::uint64_t enemyDamageDealt = 0;
        std::uint64_t archerTeleportActivations = 0;
        std::uint64_t ogrePhaseTwoActivations = 0;
        std::uint64_t ogreSummonActivations = 0;
        std::uint64_t ogreSummonCompletions = 0;
        std::uint64_t casterFireballsReleased = 0;
        std::uint64_t casterFireballHits = 0;
        std::uint64_t casterFireballBlocks = 0;
        std::uint64_t casterFireballMisses = 0;
    };

    class EvaluationLogger
    {
    public:
        explicit EvaluationLogger(
            const std::filesystem::path& directory = "evaluation/logs")
        {
            openSession(directory);
            resetMetrics();
        }

        ~EvaluationLogger()
        {
            if (enabled_)
            {
                if (trialStarted_ && !trialFinalized_)
                    finalizeTrial(lastSimulationTime_, TrialOutcome::Interrupted);
                writeSummaries(lastSimulationTime_);
                output_.flush();
            }
        }

        EvaluationLogger(const EvaluationLogger&) = delete;
        EvaluationLogger& operator=(const EvaluationLogger&) = delete;

        bool enabled() const { return enabled_; }
        const std::filesystem::path& outputPath() const { return outputPath_; }
        const std::string& sessionId() const { return sessionId_; }
        std::uint64_t trial() const { return trial_; }
        std::string trialId() const
        {
            return sessionId_ + "_trial_" + std::to_string(trial_);
        }

        void beginTrial(double startTimeSeconds, int playerStartingHp,
            std::uint64_t enemiesSpawned)
        {
            trialStartTime_ = startTimeSeconds;
            lastSimulationTime_ = startTimeSeconds;
            playerStartingHp_ = playerStartingHp;
            playerFinalHp_ = playerStartingHp;
            enemiesDefeated_ = 0;
            enemiesSpawned_ = enemiesSpawned;
            trialStarted_ = true;
            trialFinalized_ = false;
        }

        void updateTrialState(double timeSeconds, int playerCurrentHp,
            std::uint64_t enemiesDefeated, std::uint64_t enemiesSpawned)
        {
            if (!trialStarted_ || trialFinalized_)
                return;
            lastSimulationTime_ = timeSeconds;
            playerFinalHp_ = playerCurrentHp;
            enemiesDefeated_ = enemiesDefeated;
            enemiesSpawned_ = enemiesSpawned;
        }

        bool finalizeTrial(double endTimeSeconds, TrialOutcome outcome)
        {
            if (!trialStarted_ || trialFinalized_)
                return false;

            lastSimulationTime_ = endTimeSeconds;
            const double durationSeconds = std::max(0.0, endTimeSeconds - trialStartTime_);
            if (enabled_)
            {
                output_ << std::fixed << std::setprecision(3) << endTimeSeconds << ','
                    << csv(sessionId_) << ',' << trial_ << ',' << csv("trial_summary");
                for (int column = 0; column < 19; ++column)
                    output_ << ',';
                output_ << csv(trialId()) << ',' << trialStartTime_ << ',' << endTimeSeconds << ','
                    << std::setprecision(3) << durationSeconds << ','
                    << csv(outcomeName(outcome)) << ',' << playerStartingHp_ << ','
                    << playerFinalHp_ << ',' << enemiesDefeated_ << ',' << enemiesSpawned_
                    << ",,,,,," << combatMetrics_.playerAttackAttempts << ','
                    << combatMetrics_.playerSuccessfulSwings << ','
                    << combatMetrics_.playerEnemyTargetsHit << ','
                    << combatMetrics_.playerMissedSwings << ','
                    << combatMetrics_.playerDamageDealt << ','
                    << combatMetrics_.playerDamageReceived << ','
                    << combatMetrics_.enemyAttackAttempts << ','
                    << combatMetrics_.enemyAttackHits << ','
                    << combatMetrics_.enemyAttackMisses << ','
                    << combatMetrics_.enemyDamageDealt << ','
                    << combatMetrics_.archerTeleportActivations << ','
                    << combatMetrics_.ogrePhaseTwoActivations << ','
                    << combatMetrics_.ogreSummonActivations << ','
                    << combatMetrics_.ogreSummonCompletions << ','
                    << combatMetrics_.casterFireballsReleased << ','
                    << combatMetrics_.casterFireballHits << ','
                    << combatMetrics_.casterFireballBlocks << ','
                    << combatMetrics_.casterFireballMisses << ',';
                if (combatMetrics_.playerAttackAttempts != 0)
                    output_ << std::setprecision(4)
                        << static_cast<double>(combatMetrics_.playerSuccessfulSwings) /
                            combatMetrics_.playerAttackAttempts;
                output_ << ',';
                const std::uint64_t resolvedEnemyAttacks =
                    combatMetrics_.enemyAttackHits + combatMetrics_.enemyAttackMisses;
                if (resolvedEnemyAttacks != 0)
                    output_ << std::setprecision(4)
                        << static_cast<double>(combatMetrics_.enemyAttackHits) / resolvedEnemyAttacks;
                output_ << ",,\n";
            }
            trialFinalized_ = true;
            return true;
        }

        const EnemyMetrics& metrics(const std::string& enemy) const
        {
            static const EnemyMetrics empty{};
            const auto found = metrics_.find(enemy);
            return found == metrics_.end() ? empty : found->second;
        }

        const TrialCombatMetrics& combatMetrics() const { return combatMetrics_; }

        void recordBehaviourTreeTick(double timeSeconds, const std::string& enemy,
            std::uint64_t durationMicroseconds)
        {
            lastSimulationTime_ = timeSeconds;
            EnemyMetrics& values = metrics_[enemy];
            ++values.behaviourTreeTicks;
            values.behaviourTreeTotalMicroseconds += durationMicroseconds;
            values.behaviourTreeMaxMicroseconds = std::max(
                values.behaviourTreeMaxMicroseconds, durationMicroseconds);
        }

        bool recordAction(double timeSeconds, const std::string& enemy,
            const std::string& action, float playerDistance, bool lineOfSight)
        {
            lastSimulationTime_ = timeSeconds;
            const auto found = lastActions_.find(enemy);
            if (found != lastActions_.end() && found->second == action)
                return false;

            lastActions_[enemy] = action;
            EnemyMetrics& values = metrics_[enemy];
            if (action == "Retreat")
                ++values.retreats;
            writeEvent(timeSeconds, enemy, "action_change", action,
                playerDistance, lineOfSight);
            return true;
        }

        bool recordDetection(double timeSeconds, const std::string& enemy,
            bool detected, float playerDistance, bool lineOfSight)
        {
            lastSimulationTime_ = timeSeconds;
            const auto found = detectionStates_.find(enemy);
            const bool previous = found != detectionStates_.end() && found->second;
            detectionStates_[enemy] = detected;
            if (previous == detected)
                return false;

            EnemyMetrics& values = metrics_[enemy];
            const std::string event = detected ? "detection_acquired" : "detection_lost";
            if (detected)
                ++values.detectionsAcquired;
            else
                ++values.detectionsLost;
            writeEvent(timeSeconds, enemy, event, {}, playerDistance, lineOfSight);
            return true;
        }

        void recordAStar(double timeSeconds, const std::string& enemy,
            bool success, std::uint64_t durationMicroseconds)
        {
            lastSimulationTime_ = timeSeconds;
            EnemyMetrics& values = metrics_[enemy];
            ++values.aStarCalls;
            if (success)
                ++values.aStarSuccesses;
            else
                ++values.aStarFailures;
            writeEvent(timeSeconds, enemy, success ? "astar_success" : "astar_failure",
                {}, 0.f, false, durationMicroseconds);
        }

        std::uint64_t recordCombat(double timeSeconds, const std::string& enemy,
            const std::string& event, float playerDistance = 0.f,
            bool lineOfSight = false, const std::string& actorId = {},
            const std::string& targetType = {}, const std::string& targetId = {},
            std::uint64_t attackId = 0, int damage = 0)
        {
            lastSimulationTime_ = timeSeconds;
            const bool isPlayer = actorId == "player" || enemy == "Player";
            const bool isAttackAttempt = event == "attack_attempt" ||
                event == "player_attack_attempt";
            if (isAttackAttempt && attackId == 0)
                attackId = nextAttackId_++;

            if (isPlayer)
            {
                if (event == "player_attack_attempt")
                    ++combatMetrics_.playerAttackAttempts;
                else if (event == "player_attack_hit")
                {
                    ++combatMetrics_.playerEnemyTargetsHit;
                    if (attackId != 0 && playerHitAttackIds_.insert(attackId).second)
                        ++combatMetrics_.playerSuccessfulSwings;
                }
                else if (event == "player_attack_miss")
                    ++combatMetrics_.playerMissedSwings;
                else if (event == "damage_applied")
                {
                    combatMetrics_.playerDamageDealt += static_cast<std::uint64_t>(damage);
                    if (!targetType.empty() && targetType != "Player")
                        metrics_[targetType].damageReceived += static_cast<std::uint64_t>(damage);
                }
            }
            else
            {
                EnemyMetrics& values = metrics_[enemy];
                if (event == "attack_attempt")
                {
                    ++values.attacks;
                    ++combatMetrics_.enemyAttackAttempts;
                }
                if (event == "attack_hit" || event == "fireball_hit")
                {
                    ++values.hits;
                    ++combatMetrics_.enemyAttackHits;
                    if (event == "fireball_hit") ++combatMetrics_.casterFireballHits;
                }
                if (event == "attack_miss" || event == "fireball_blocked" ||
                    event == "fireball_miss")
                {
                    ++values.misses;
                    ++combatMetrics_.enemyAttackMisses;
                    if (event == "fireball_blocked") ++combatMetrics_.casterFireballBlocks;
                    if (event == "fireball_miss") ++combatMetrics_.casterFireballMisses;
                }
                if (event == "damage_applied")
                {
                    values.damageDealt += static_cast<std::uint64_t>(damage);
                    combatMetrics_.enemyDamageDealt += static_cast<std::uint64_t>(damage);
                    if (targetType == "Player")
                        combatMetrics_.playerDamageReceived += static_cast<std::uint64_t>(damage);
                    else if (!targetType.empty())
                        metrics_[targetType].damageReceived += static_cast<std::uint64_t>(damage);
                }
                if (event == "archer_teleport")
                    ++combatMetrics_.archerTeleportActivations;
                if (event == "ogre_phase2_activated")
                    ++combatMetrics_.ogrePhaseTwoActivations;
                if (event == "summon_activated")
                    ++combatMetrics_.ogreSummonActivations;
                if (event == "summon_completed")
                    ++combatMetrics_.ogreSummonCompletions;
                if (event == "fireball_release")
                    ++combatMetrics_.casterFireballsReleased;
                if (event == "recovery_started") ++values.recoveries;
            }

            writeEvent(timeSeconds, enemy, event, {}, playerDistance, lineOfSight,
                0, actorId, targetType, targetId, attackId, damage);
            return attackId;
        }

        bool finishPlayerAttack(double timeSeconds, std::uint64_t attackId)
        {
            if (attackId == 0 || playerHitAttackIds_.find(attackId) != playerHitAttackIds_.end())
                return false;
            recordCombat(timeSeconds, "Player", "player_attack_miss", 0.f, false,
                "player", {}, {}, attackId);
            return true;
        }

        // Finish the current run and begin a separately counted restart trial.
        void startNewTrial(double previousTrialTime, int playerStartingHp,
            std::uint64_t initialEnemiesSpawned)
        {
            if (trialStarted_ && !trialFinalized_)
                finalizeTrial(previousTrialTime, TrialOutcome::Interrupted);
            writeSummaries(previousTrialTime);
            ++trial_;
            resetMetrics();
            lastActions_.clear();
            detectionStates_.clear();
            combatMetrics_ = {};
            playerHitAttackIds_.clear();
            nextAttackId_ = 1;
            beginTrial(0.0, playerStartingHp, initialEnemiesSpawned);
        }

    private:
        static const char* outcomeName(TrialOutcome outcome)
        {
            switch (outcome)
            {
            case TrialOutcome::Victory: return "Victory";
            case TrialOutcome::GameOver: return "GameOver";
            case TrialOutcome::Interrupted: return "Interrupted";
            }
            return "Interrupted";
        }

        static std::string csv(const std::string& value)
        {
            std::string escaped = "\"";
            for (char character : value)
            {
                if (character == '"')
                    escaped += '"';
                escaped += character;
            }
            escaped += '"';
            return escaped;
        }

        void openSession(const std::filesystem::path& directory)
        {
            try
            {
                std::error_code error;
                std::filesystem::create_directories(directory, error);
                if (error)
                    return;

                const auto now = std::chrono::system_clock::now().time_since_epoch();
                const auto stamp = std::chrono::duration_cast<std::chrono::microseconds>(now).count();
                static std::atomic<std::uint64_t> sequence{ 0 };
                sessionId_ = std::to_string(stamp) + "_" +
                    std::to_string(sequence.fetch_add(1, std::memory_order_relaxed));
                outputPath_ = directory / ("session_" + sessionId_ + ".csv");
                unsigned int suffix = 1;
                while (std::filesystem::exists(outputPath_, error) && !error)
                    outputPath_ = directory / ("session_" + sessionId_ + "_" +
                        std::to_string(suffix++) + ".csv");
                if (error)
                    return;

                output_.open(outputPath_, std::ios::out | std::ios::trunc);
                if (!output_)
                    return;

                enabled_ = true;
                output_ << "timestamp_s,session_id,trial,event,enemy,action,player_distance_world,"
                    "line_of_sight,duration_us,bt_ticks,bt_average_us,bt_max_us,astar_calls,"
                    "astar_successes,astar_failures,attacks,hits,misses,retreats,recoveries,"
                    "detections_acquired,detections_lost,trial_id,trial_start_time_s,"
                    "trial_end_time_s,trial_duration_s,trial_outcome,player_start_hp,"
                    "player_final_hp,enemies_defeated,enemies_spawned,actor_id,target_type,"
                    "target_id,attack_id,damage,player_attack_attempts,player_successful_swings,"
                    "player_enemy_targets_hit,player_missed_swings,player_damage_dealt,"
                    "player_damage_received,enemy_attack_attempts,enemy_attack_hits,"
                    "enemy_attack_misses,trial_total_enemy_damage_dealt,archer_teleport_activations,"
                    "ogre_phase2_activations,ogre_summon_activations,ogre_summon_completions,"
                    "caster_fireballs_released,caster_fireball_hits,caster_fireball_blocks,"
                    "caster_fireball_misses,player_swing_success_rate,enemy_attack_hit_rate,"
                    "per_enemy_damage_dealt,enemy_damage_received\n";
            }
            catch (...)
            {
                enabled_ = false;
            }
        }

        void resetMetrics()
        {
            metrics_.clear();
            metrics_.emplace("Skeleton Guard", EnemyMetrics{});
            metrics_.emplace("Goblin Archer", EnemyMetrics{});
            metrics_.emplace("Dungeon Ogre", EnemyMetrics{});
            metrics_.emplace("Melee Goblin A", EnemyMetrics{});
            metrics_.emplace("Melee Goblin B", EnemyMetrics{});
            metrics_.emplace("Goblin Caster", EnemyMetrics{});
        }

        void writeEvent(double timeSeconds, const std::string& enemy,
            const std::string& event, const std::string& action = {},
            float playerDistance = 0.f, bool lineOfSight = false,
            std::uint64_t durationMicroseconds = 0,
            const std::string& actorId = {}, const std::string& targetType = {},
            const std::string& targetId = {}, std::uint64_t attackId = 0, int damage = 0)
        {
            if (!enabled_)
                return;
            output_ << std::fixed << std::setprecision(3) << timeSeconds << ','
                << csv(sessionId_) << ',' << trial_ << ',' << csv(event) << ','
                << csv(enemy) << ',' << csv(action) << ',' << std::setprecision(1)
                << playerDistance << ',' << (lineOfSight ? 1 : 0) << ','
                << durationMicroseconds;
            for (int column = 0; column < 14; ++column)
                output_ << ',';
            output_ << csv(trialId());
            for (int column = 0; column < 9; ++column)
                output_ << ',';
            output_ << csv(actorId) << ',' << csv(targetType) << ',' << csv(targetId) << ','
                << attackId << ',' << damage << ",,,,,,,,,,,,,,,,,,,,,,\n";
        }

        void writeSummaries(double timeSeconds)
        {
            if (!enabled_)
                return;
            for (const auto& entry : metrics_)
            {
                const EnemyMetrics& values = entry.second;
                const double average = values.behaviourTreeTicks == 0 ? 0.0 :
                    static_cast<double>(values.behaviourTreeTotalMicroseconds) /
                    static_cast<double>(values.behaviourTreeTicks);
                output_ << std::fixed << std::setprecision(3) << timeSeconds << ','
                    << csv(sessionId_) << ',' << trial_ << ",\"summary\"," << csv(entry.first)
                    << ",,,," << 0 << ',' << values.behaviourTreeTicks << ','
                    << std::setprecision(2) << average << ',' << values.behaviourTreeMaxMicroseconds
                    << ',' << values.aStarCalls << ',' << values.aStarSuccesses << ','
                    << values.aStarFailures << ',' << values.attacks << ',' << values.hits << ','
                    << values.misses << ',' << values.retreats << ',' << values.recoveries << ','
                    << values.detectionsAcquired << ',' << values.detectionsLost;
                output_ << ',' << csv(trialId());
                for (int column = 0; column < 33; ++column)
                    output_ << ',';
                const std::uint64_t resolvedAttacks = values.hits + values.misses;
                if (resolvedAttacks != 0)
                    output_ << static_cast<double>(values.hits) / resolvedAttacks;
                output_ << ',' << values.damageDealt << ',' << values.damageReceived;
                output_ << '\n';
            }
        }

        std::ofstream output_;
        std::filesystem::path outputPath_;
        std::string sessionId_;
        bool enabled_ = false;
        std::uint64_t trial_ = 1;
        double lastSimulationTime_ = 0.0;
        double trialStartTime_ = 0.0;
        int playerStartingHp_ = 0;
        int playerFinalHp_ = 0;
        std::uint64_t enemiesDefeated_ = 0;
        std::uint64_t enemiesSpawned_ = 0;
        bool trialStarted_ = false;
        bool trialFinalized_ = false;
        TrialCombatMetrics combatMetrics_{};
        std::set<std::uint64_t> playerHitAttackIds_;
        std::uint64_t nextAttackId_ = 1;
        std::map<std::string, EnemyMetrics> metrics_;
        std::map<std::string, std::string> lastActions_;
        std::map<std::string, bool> detectionStates_;
    };
}
