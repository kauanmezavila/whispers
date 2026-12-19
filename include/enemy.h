#ifndef ENEMY_H
#define ENEMY_H

#include "player.h"
#include <stdbool.h>
#include <stdint.h>

#define ENEMY_MAX_COUNT 24

typedef enum EnemyState
{
    ENEMY_STATE_PATROL = 0,
    ENEMY_STATE_INVESTIGATE,
    ENEMY_STATE_CHASE,
    ENEMY_STATE_ATTACK
} EnemyState;

typedef enum EnemyEvent
{
    ENEMY_EVENT_SPAWNED = 1u << 0,
    ENEMY_EVENT_SPOTTED_PLAYER = 1u << 1,
    ENEMY_EVENT_LOST_PLAYER = 1u << 2,
    ENEMY_EVENT_HEARD_SHOT = 1u << 3,
    ENEMY_EVENT_HEARD_FOOTSTEPS = 1u << 4,
    ENEMY_EVENT_ATTACK_READY = 1u << 5,
    ENEMY_EVENT_DAMAGED = 1u << 6,
    ENEMY_EVENT_DIED = 1u << 7
} EnemyEvent;

typedef struct Enemy
{
    bool active;
    bool alive;
    bool dying;
    bool canSeePlayer;
    bool heardPlayer;
    bool inAttackRange;
    bool despawning;
    double despawnStartTime;

    EnemyState state;
    unsigned int pendingEvents;

    Vector3 position;
    Vector3 velocity;
    Vector3 facing;
    Vector3 targetPosition;
    Vector3 lastKnownPlayerPosition;

    float health;
    float maxHealth;
    float movementPhase;
    int animationIndex;
    int animationState;
    float animationFrame;
    bool animationOneShot;

    double lostSightTime;
    double nextAttackTime;
    double attackVisualTime;
    double lastDamageTime;
} Enemy;

typedef struct EnemySystem
{
    Enemy enemies[ENEMY_MAX_COUNT];
    Model model;
    ModelAnimation *animations;
    int animationCount;
    int idleAnimation;
    int walkAnimation;
    int deathAnimation;
    BoundingBox modelBounds;
    bool modelLoaded;
    float modelScale;
    uint32_t randomState;
    double nextSpawnTime;
    float frenzyIntensity;
    bool frenzyMode;
    bool initialized;
} EnemySystem;

void EnemySystemInit(EnemySystem *system, Vector3 playerPosition);
void EnemySystemSetFrenzyIntensity(EnemySystem *system, float intensity);
void EnemySystemSetFrenzy(EnemySystem *system, bool enabled);
void EnemySystemUpdate(EnemySystem *system, const Player *player, bool playerFired);
void EnemySystemDraw(EnemySystem *system);
void EnemySystemUnload(EnemySystem *system);

int EnemySystemCapacity(void);
bool EnemyIsActive(const EnemySystem *system, int index);
EnemyState EnemyGetState(const EnemySystem *system, int index);
Vector3 EnemyGetPosition(const EnemySystem *system, int index);
BoundingBox EnemyGetBounds(const EnemySystem *system, int index);
unsigned int EnemyConsumeEvents(EnemySystem *system, int index);
void EnemyApplyDamage(EnemySystem *system, int index, float damage);

#endif
