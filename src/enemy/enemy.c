#include "enemy.h"
#include "world.h"
#include "raymath.h"

#include <math.h>
#include <stddef.h>

#define ENEMY_ANIMATION_FPS 24.0f
#define ENEMY_COMBAT_ANIMATION_MULTIPLIER 15.0f
#define ENEMY_MODEL_PATH "assets/enemies/enemy-animated.glb"
#define INITIAL_ENEMY_COUNT 3
#define ENEMY_SIGHT_RANGE 100.0f
#define ENEMY_SHOT_HEARING_RANGE 500.0f
#define ENEMY_ATTACK_RANGE 2.8f
#define ENEMY_DESPAWN_DISTANCE 96.0f
#define ENEMY_MODEL_SCALE 1.0f
#define ENEMY_MODEL_YAW_OFFSET_DEG 0
#define ENEMY_MAX_SLOPE 1.15f
#define ENEMY_DESPAWN_DURATION 1.15f
#define ENEMY_DAMAGE_GLITCH_DURATION 0.9f

static uint32_t RandomNext(EnemySystem *system)
{
    uint32_t value = system->randomState;
    value ^= value << 13;
    value ^= value >> 17;
    value ^= value << 5;
    system->randomState = value ? value : 0xA341316Cu;
    return system->randomState;
}

static float Random01(EnemySystem *system)
{
    return (RandomNext(system) & 0x00ffffffu) / 16777215.0f;
}

static float RandomRange(EnemySystem *system, float min, float max)
{
    return min + (max - min) * Random01(system);
}

static int FindAnimation(const EnemySystem *system, const char *name)
{
    for (int i = 0; i < system->animationCount; i++)
        if (TextIsEqual(system->animations[i].name, name))
            return i;
    return -1;
}

static void SelectStateAnimation(EnemySystem *system, Enemy *enemy, bool force)
{
    int animation = system->idleAnimation;
    bool moving = Vector3LengthSqr(enemy->velocity) > 0.04f;
    if (enemy->state != ENEMY_STATE_ATTACK && moving &&
        system->walkAnimation >= 0)
        animation = system->walkAnimation;

    if (force || enemy->animationIndex != animation)
    {
        enemy->animationIndex = animation;
        enemy->animationFrame = 0.0f;
        enemy->animationOneShot = false;
    }
    enemy->animationState = (int)enemy->state;
}

static int ActiveEnemyCount(const EnemySystem *system)
{
    int count = 0;
    for (int i = 0; i < ENEMY_MAX_COUNT; i++)
        if (system->enemies[i].active && system->enemies[i].alive)
            count++;
    return count;
}

static float TerrainSlope(float x, float z)
{
    float dx = (WorldGetHeight(x + 1.0f, z) - WorldGetHeight(x - 1.0f, z)) * 0.5f;
    float dz = (WorldGetHeight(x, z + 1.0f) - WorldGetHeight(x, z - 1.0f)) * 0.5f;
    return sqrtf(dx * dx + dz * dz);
}

static Vector3 RandomGroundPosition(EnemySystem *system, Vector3 center,
                                    float minRadius, float maxRadius)
{
    Vector3 result = center;
    for (int attempt = 0; attempt < 24; attempt++)
    {
        float angle = RandomRange(system, 0.0f, 2.0f * PI);
        float radius = RandomRange(system, minRadius, maxRadius);
        float x = center.x + cosf(angle) * radius;
        float z = center.z + sinf(angle) * radius;
        if (TerrainSlope(x, z) > ENEMY_MAX_SLOPE)
            continue;

        result = (Vector3){x, WorldGetHeight(x, z), z};
        return result;
    }

    float angle = RandomRange(system, 0.0f, 2.0f * PI);
    float radius = (minRadius + maxRadius) * 0.5f;
    result.x = center.x + cosf(angle) * radius;
    result.z = center.z + sinf(angle) * radius;
    result.y = WorldGetHeight(result.x, result.z);
    return result;
}

static void ChoosePatrolTarget(EnemySystem *system, Enemy *enemy)
{
    enemy->targetPosition = RandomGroundPosition(system, enemy->position, 8.0f, 22.0f);
}

static void SpawnEnemy(EnemySystem *system, Enemy *enemy, Vector3 playerPosition)
{
    *enemy = (Enemy){0};
    enemy->active = true;
    enemy->alive = true;
    enemy->state = ENEMY_STATE_PATROL;
    enemy->position = RandomGroundPosition(system, playerPosition, 38.0f, 72.0f);
    float facingAngle = RandomRange(system, 0.0f, 2.0f * PI);
    enemy->facing = (Vector3){cosf(facingAngle), 0.0f, sinf(facingAngle)};
    enemy->health = 100.0f;
    enemy->maxHealth = 100.0f;
    enemy->movementPhase = RandomRange(system, 0.0f, 2.0f * PI);
    enemy->animationIndex = -1;
    enemy->animationState = -1;
    enemy->pendingEvents = ENEMY_EVENT_SPAWNED;
    enemy->lastKnownPlayerPosition = playerPosition;
    enemy->nextAttackTime = GetTime() + 1.0;
    ChoosePatrolTarget(system, enemy);
}

void EnemySystemInit(EnemySystem *system, Vector3 playerPosition)
{
    *system = (EnemySystem){0};
    system->randomState = (uint32_t)(GetTime() * 1000000.0) ^
                          (uint32_t)(playerPosition.x * 7919.0f) ^
                          (uint32_t)(playerPosition.z * 104729.0f) ^ 0x9E3779B9u;
    if (system->randomState == 0)
        system->randomState = 0xA341316Cu;

    system->modelScale = ENEMY_MODEL_SCALE;
    system->idleAnimation = -1;
    system->walkAnimation = -1;
    system->deathAnimation = -1;
    if (FileExists(ENEMY_MODEL_PATH))
    {
        system->model = LoadModel(ENEMY_MODEL_PATH);
        system->modelLoaded = IsModelValid(system->model);
        if (system->modelLoaded)
        {
            system->modelBounds = GetModelBoundingBox(system->model);
            system->animations = LoadModelAnimations(ENEMY_MODEL_PATH,
                                                     &system->animationCount);
            if (system->animations != NULL && system->animationCount > 0)
            {
                system->idleAnimation = FindAnimation(system, "Idle");
                system->walkAnimation = FindAnimation(system, "Walk");
                system->deathAnimation = FindAnimation(system, "Death");
                if (system->idleAnimation < 0)
                    system->idleAnimation = 0;
                TraceLog(LOG_INFO, "Loaded %d enemy animations (Idle=%d, Walk=%d, Death=%d).",
                         system->animationCount, system->idleAnimation,
                         system->walkAnimation, system->deathAnimation);
            }
            else
            {
                system->animationCount = 0;
                TraceLog(LOG_WARNING, "Enemy model loaded, but no animation clips were found.");
            }
            TraceLog(LOG_INFO,
                     "Enemy model loaded: %.2f x %.2f x %.2f.",
                     system->modelBounds.max.x - system->modelBounds.min.x,
                     system->modelBounds.max.y - system->modelBounds.min.y,
                     system->modelBounds.max.z - system->modelBounds.min.z);
        }
        else
        {
            TraceLog(LOG_ERROR, "Enemy model failed to load: %s.", ENEMY_MODEL_PATH);
        }
    }
    else
    {
        TraceLog(LOG_ERROR, "Enemy model not found: %s.", ENEMY_MODEL_PATH);
    }

    for (int i = 0; i < INITIAL_ENEMY_COUNT; i++)
        SpawnEnemy(system, &system->enemies[i], playerPosition);

    system->nextSpawnTime = GetTime() + RandomRange(system, 12.0f, 20.0f);
    system->initialized = true;
}

void EnemySystemSetFrenzy(EnemySystem *system, bool enabled)
{
    if (system == NULL || !system->initialized || system->frenzyMode == enabled)
        return;

    system->frenzyMode = enabled;
    if (enabled)
    {
        system->frenzyIntensity = 1.0f;
        system->nextSpawnTime = GetTime();
        return;
    }

    // The calm phase should actually be safe: remove remaining threats and
    // prevent the normal ambient spawn timer from restarting.
    for (int i = 0; i < ENEMY_MAX_COUNT; i++)
        system->enemies[i].active = false;
    system->frenzyIntensity = 0.0f;
    system->nextSpawnTime = INFINITY;
}

void EnemySystemSetFrenzyIntensity(EnemySystem *system, float intensity)
{
    if (system == NULL || !system->initialized)
        return;

    intensity = fmaxf(0.0f, fminf(1.0f, intensity));
    if (system->frenzyIntensity <= 0.0f && intensity > 0.0f)
        system->nextSpawnTime = GetTime() + 4.0;
    system->frenzyIntensity = intensity;
}

static bool HasLineOfSight(Vector3 enemyPosition, Vector3 playerPosition)
{
    Vector3 start = Vector3Add(enemyPosition, (Vector3){0.0f, 1.45f, 0.0f});
    Vector3 target = Vector3Add(playerPosition, (Vector3){0.0f, 1.2f, 0.0f});
    Vector3 delta = Vector3Subtract(target, start);
    float distance = Vector3Length(delta);
    if (distance <= 0.1f)
        return true;

    Ray sightRay = {start, Vector3Scale(delta, 1.0f / distance)};
    Vector3 terrainHit;
    if (WorldRaycastTerrain(sightRay, distance - 0.35f, &terrainHit))
        return false;
    return true;
}

static void SetEnemyState(Enemy *enemy, EnemyState state)
{
    if (enemy->state == state)
        return;
    enemy->state = state;
}

static void UpdateEnemyMovement(EnemySystem *system, Enemy *enemy,
                                Vector3 playerPosition, float deltaTime,
                                double now)
{
    Vector3 toPlayer = {playerPosition.x - enemy->position.x, 0.0f,
                        playerPosition.z - enemy->position.z};
    float playerDistance = Vector3Length(toPlayer);

    if (enemy->canSeePlayer)
    {
        enemy->lastKnownPlayerPosition = playerPosition;
        enemy->lostSightTime = now;
        if (playerDistance <= ENEMY_ATTACK_RANGE)
            SetEnemyState(enemy, ENEMY_STATE_ATTACK);
        else
            SetEnemyState(enemy, ENEMY_STATE_CHASE);
    }
    else if (enemy->state == ENEMY_STATE_CHASE && now - enemy->lostSightTime > 4.0)
    {
        enemy->targetPosition = enemy->lastKnownPlayerPosition;
        SetEnemyState(enemy, ENEMY_STATE_INVESTIGATE);
    }

    if (enemy->state == ENEMY_STATE_ATTACK && playerDistance > ENEMY_ATTACK_RANGE * 1.4f)
        SetEnemyState(enemy, enemy->canSeePlayer ? ENEMY_STATE_CHASE : ENEMY_STATE_INVESTIGATE);

    if (enemy->state == ENEMY_STATE_ATTACK)
    {
        enemy->inAttackRange = playerDistance <= ENEMY_ATTACK_RANGE;
        if (enemy->inAttackRange && now >= enemy->nextAttackTime)
        {
            enemy->pendingEvents |= ENEMY_EVENT_ATTACK_READY;
            enemy->attackVisualTime = now;
            enemy->nextAttackTime = now + 1.4;
        }
    }
    else
    {
        enemy->inAttackRange = false;
    }

    Vector3 destination = enemy->targetPosition;
    float moveSpeed = 1.5f;
    if (enemy->state == ENEMY_STATE_CHASE)
    {
        destination = playerPosition;
        moveSpeed = 20.2f;
    }
    else if (enemy->state == ENEMY_STATE_INVESTIGATE)
    {
        moveSpeed = 3.2f;
    }
    else if (enemy->state == ENEMY_STATE_ATTACK)
    {
        destination = playerPosition;
        moveSpeed = 0.0f;
    }

    Vector3 toTarget = {destination.x - enemy->position.x, 0.0f,
                        destination.z - enemy->position.z};
    float targetDistance = Vector3Length(toTarget);
    if ((enemy->state == ENEMY_STATE_PATROL && targetDistance < 1.5f) ||
        (enemy->state == ENEMY_STATE_INVESTIGATE && targetDistance < 1.8f))
    {
        if (enemy->state == ENEMY_STATE_PATROL)
            ChoosePatrolTarget(system, enemy);
        else
        {
            SetEnemyState(enemy, ENEMY_STATE_PATROL);
            ChoosePatrolTarget(system, enemy);
        }
        destination = enemy->targetPosition;
        toTarget = (Vector3){destination.x - enemy->position.x, 0.0f,
                             destination.z - enemy->position.z};
        targetDistance = Vector3Length(toTarget);
        moveSpeed = 10.5f;
    }

    Vector3 desiredVelocity = {0};
    if (targetDistance > 0.05f && moveSpeed > 0.0f)
        desiredVelocity = Vector3Scale(toTarget, moveSpeed / targetDistance);

    Vector3 velocityChange = Vector3Subtract(desiredVelocity, enemy->velocity);
    float changeLength = Vector3Length(velocityChange);
    float maxChange = 7.0f * deltaTime;
    if (changeLength > maxChange && changeLength > 0.0f)
        velocityChange = Vector3Scale(velocityChange, maxChange / changeLength);
    enemy->velocity = Vector3Add(enemy->velocity, velocityChange);
    enemy->velocity.y = 0.0f;

    Vector3 nextPosition = Vector3Add(enemy->position,
                                      Vector3Scale(enemy->velocity, deltaTime));
    float slope = TerrainSlope(nextPosition.x, nextPosition.z);
    if (slope > ENEMY_MAX_SLOPE)
    {
        enemy->velocity.x *= 0.25f;
        enemy->velocity.z *= 0.25f;
    }
    else
    {
        enemy->position.x = nextPosition.x;
        enemy->position.z = nextPosition.z;
    }
    enemy->position.y = WorldGetHeight(enemy->position.x, enemy->position.z);

    Vector3 horizontalVelocity = {enemy->velocity.x, 0.0f, enemy->velocity.z};
    if (Vector3Length(horizontalVelocity) > 0.15f)
    {
        Vector3 desiredFacing = Vector3Normalize(horizontalVelocity);
        float turnBlend = fminf(1.0f, deltaTime * 7.0f);
        enemy->facing = Vector3Normalize(Vector3Lerp(enemy->facing,
                                                     desiredFacing,
                                                     turnBlend));
    }
    else if (enemy->state == ENEMY_STATE_ATTACK && playerDistance > 0.01f)
    {
        enemy->facing = Vector3Normalize(toPlayer);
    }

    if (enemy->canSeePlayer && playerDistance > 0.01f &&
        (enemy->state == ENEMY_STATE_CHASE || enemy->state == ENEMY_STATE_ATTACK))
        enemy->facing = Vector3Normalize(toPlayer);
}

void EnemySystemUpdate(EnemySystem *system, const Player *player, bool playerFired)
{
    if (!system->initialized || player == NULL)
        return;

    float deltaTime = GetFrameTime();
    if (deltaTime > 0.05f)
        deltaTime = 0.05f;
    double now = GetTime();
    Vector3 playerPosition = {
        player->camera.position.x,
        WorldGetHeight(player->camera.position.x, player->camera.position.z),
        player->camera.position.z};

    const float despawnDistanceSqr = ENEMY_DESPAWN_DISTANCE *
                                     ENEMY_DESPAWN_DISTANCE;
    for (int i = 0; i < ENEMY_MAX_COUNT; i++)
    {
        Enemy *enemy = &system->enemies[i];
        if (!enemy->active)
            continue;

        float dx = enemy->position.x - playerPosition.x;
        float dz = enemy->position.z - playerPosition.z;
        if (dx * dx + dz * dz > despawnDistanceSqr)
        {
            enemy->active = false;
            enemy->dying = false;
        }
    }

    int activeCount = ActiveEnemyCount(system);

    if (activeCount < ENEMY_MAX_COUNT && now >= system->nextSpawnTime)
    {
        for (int i = 0; i < ENEMY_MAX_COUNT; i++)
        {
            if (!system->enemies[i].active)
            {
                SpawnEnemy(system, &system->enemies[i], playerPosition);
                float spawnDelayMin = system->frenzyIntensity > 0.0f
                                          ? 4.0f + (0.25f - 4.0f) * system->frenzyIntensity
                                          : 12.0f;
                float spawnDelayMax = system->frenzyIntensity > 0.0f
                                          ? 6.0f + (0.4f - 6.0f) * system->frenzyIntensity
                                          : 22.0f;
                system->nextSpawnTime = now + RandomRange(
                    system, spawnDelayMin, spawnDelayMax);
                break;
            }
        }
    }

    float playerSpeed = Vector2Length(player->velocity);
    for (int i = 0; i < ENEMY_MAX_COUNT; i++)
    {
        Enemy *enemy = &system->enemies[i];
        if (!enemy->active)
            continue;

        if (enemy->dying)
        {
            float deathAge = (float)(now - enemy->despawnStartTime);
            if (system->deathAnimation >= 0 && system->animationCount > 0)
            {
                ModelAnimation death = system->animations[system->deathAnimation];
                enemy->animationFrame += deltaTime * ENEMY_ANIMATION_FPS;
                if (enemy->animationFrame >= (float)(death.keyframeCount - 1))
                    enemy->animationFrame = (float)(death.keyframeCount - 1);
            }
            if (deathAge >= ENEMY_DESPAWN_DURATION)
            {
                enemy->active = false;
                enemy->dying = false;
                system->nextSpawnTime = fmin(system->nextSpawnTime, now + 10.0);
            }
            continue;
        }
        if (!enemy->alive)
            continue;

        enemy->heardPlayer = false;
        Vector3 toPlayer = {playerPosition.x - enemy->position.x, 0.0f,
                            playerPosition.z - enemy->position.z};
        float distance = Vector3Length(toPlayer);

        if (playerFired && distance <= ENEMY_SHOT_HEARING_RANGE)
        {
            enemy->heardPlayer = true;
            enemy->pendingEvents |= ENEMY_EVENT_HEARD_SHOT;
            if (!enemy->canSeePlayer)
            {
                enemy->targetPosition = playerPosition;
                if (enemy->state != ENEMY_STATE_CHASE)
                    SetEnemyState(enemy, ENEMY_STATE_INVESTIGATE);
            }
        }
        else if (playerSpeed > 3.0f && distance <= 18.0f + playerSpeed * 1.2f)
        {
            enemy->heardPlayer = true;
            enemy->pendingEvents |= ENEMY_EVENT_HEARD_FOOTSTEPS;
            if (!enemy->canSeePlayer)
            {
                enemy->targetPosition = playerPosition;
                if (enemy->state == ENEMY_STATE_PATROL)
                    SetEnemyState(enemy, ENEMY_STATE_INVESTIGATE);
            }
        }

        bool wasSeeingPlayer = enemy->canSeePlayer;
        enemy->canSeePlayer = false;
        if (distance <= ENEMY_SIGHT_RANGE && distance > 0.01f)
        {
            Vector3 directionToPlayer = Vector3Scale(toPlayer, 1.0f / distance);
            float facingDot = Vector3DotProduct(enemy->facing, directionToPlayer);
            if (facingDot >= 0.25f && HasLineOfSight(enemy->position,
                                                     player->camera.position))
                enemy->canSeePlayer = true;
        }

        if (enemy->canSeePlayer && !wasSeeingPlayer)
            enemy->pendingEvents |= ENEMY_EVENT_SPOTTED_PLAYER;
        if (!enemy->canSeePlayer && wasSeeingPlayer)
            enemy->pendingEvents |= ENEMY_EVENT_LOST_PLAYER;

        UpdateEnemyMovement(system, enemy, playerPosition, deltaTime, now);
        SelectStateAnimation(system, enemy, false);
        if (system->animationCount > 0 && enemy->animationIndex >= 0)
        {
            ModelAnimation animation = system->animations[enemy->animationIndex];
            float lastFrame = (float)(animation.keyframeCount - 1);
            if (enemy->animationOneShot)
            {
                // One-shot clips such as attack/death always use the base rate.
                enemy->animationFrame += deltaTime * ENEMY_ANIMATION_FPS;
                if (enemy->animationFrame >= lastFrame)
                {
                    enemy->animationIndex = system->idleAnimation;
                    enemy->animationFrame = 0.0f;
                    enemy->animationOneShot = false;
                }
            }
            else if (animation.keyframeCount > 1)
            {
                float playbackSpeed = ENEMY_ANIMATION_FPS;
                // Speed up the animation while chasing or attacking.
                if (enemy->state == ENEMY_STATE_CHASE ||
                    enemy->state == ENEMY_STATE_ATTACK)
                    playbackSpeed *= ENEMY_COMBAT_ANIMATION_MULTIPLIER;

                enemy->animationFrame = fmodf(enemy->animationFrame + deltaTime * playbackSpeed,
                                              (float)animation.keyframeCount);
            }
        }
    }
}

void EnemySystemDraw(EnemySystem *system)
{
    if (!system->initialized)
        return;

    for (int i = 0; i < ENEMY_MAX_COUNT; i++)
    {
        Enemy *enemy = &system->enemies[i];
        if (!enemy->active)
            continue;

        if (system->modelLoaded)
        {
            float now = (float)GetTime();
            float yaw = atan2f(enemy->facing.x, enemy->facing.z) * RAD2DEG +
                        ENEMY_MODEL_YAW_OFFSET_DEG;
            float yawRadians = yaw * DEG2RAD;
            if (system->animationCount > 0 && enemy->animationIndex >= 0 &&
                enemy->animationIndex < system->animationCount)
                UpdateModelAnimation(system->model,
                                     system->animations[enemy->animationIndex],
                                     enemy->animationFrame);

            float movement = fminf(1.0f, Vector3Length(enemy->velocity) / 3.2f);
            float bob = fabsf(sinf(now * 9.0f + enemy->movementPhase)) *
                        0.045f * movement;
            float centerX = (system->modelBounds.min.x + system->modelBounds.max.x) * 0.5f;
            float centerZ = (system->modelBounds.min.z + system->modelBounds.max.z) * 0.5f;
            float halfWidth = (system->modelBounds.max.x - system->modelBounds.min.x) * 0.25f;
            float halfDepth = (system->modelBounds.max.z - system->modelBounds.min.z) * 0.25f;
            const float localX[4] = {-halfWidth, halfWidth, -halfWidth, halfWidth};
            const float localZ[4] = {halfDepth, halfDepth, -halfDepth, -halfDepth};
            float supportHeight = 0.0f;
            for (int foot = 0; foot < 4; foot++)
            {
                float dx = localX[foot] * cosf(yawRadians) + localZ[foot] * sinf(yawRadians);
                float dz = -localX[foot] * sinf(yawRadians) + localZ[foot] * cosf(yawRadians);
                supportHeight += WorldGetHeight(enemy->position.x + dx,
                                                enemy->position.z + dz);
            }
            supportHeight *= 0.25f;

            float attackAge = now - (float)enemy->attackVisualTime;
            float attackLunge = (attackAge >= 0.0f && attackAge < 0.24f)
                                    ? sinf((1.0f - attackAge / 0.24f) * PI) * 0.22f
                                    : 0.0f;
            float cosYaw = cosf(yawRadians);
            float sinYaw = sinf(yawRadians);
            Vector3 drawPosition = {
                enemy->position.x + enemy->facing.x * attackLunge -
                    (centerX * cosYaw + centerZ * sinYaw) * system->modelScale,
                supportHeight - system->modelBounds.min.y * system->modelScale + bob,
                enemy->position.z + enemy->facing.z * attackLunge -
                    (-centerX * sinYaw + centerZ * cosYaw) * system->modelScale};
            Vector3 side = {-enemy->facing.z, 0.0f, enemy->facing.x};

            float damageStrength = 0.0f;
            if (enemy->lastDamageTime > 0.0)
            {
                float damageAge = now - (float)enemy->lastDamageTime;
                if (damageAge >= 0.0f && damageAge < ENEMY_DAMAGE_GLITCH_DURATION)
                    damageStrength = expf(-damageAge * 3.5f);
            }

            float deathProgress = 0.0f;
            if (enemy->despawning)
            {
                deathProgress = (now - (float)enemy->despawnStartTime) /
                                ENEMY_DESPAWN_DURATION;
                deathProgress = fmaxf(0.0f, fminf(1.0f, deathProgress));
            }

            float pulse = 0.5f + 0.5f * sinf(now * 13.0f + enemy->movementPhase);
            float ambientOffset = (0.009f + pulse * 0.006f) * system->modelScale;
            float damageOffset = damageStrength * 0.11f * system->modelScale;
            float deathOffset = deathProgress * 0.24f * system->modelScale;
            float offset = ambientOffset + damageOffset + deathOffset;
            float flicker = 0.7f + 0.3f * fabsf(sinf(now * 37.0f + enemy->movementPhase));
            float alphaScale = 1.0f - deathProgress;
            float shrink = 1.0f - deathProgress * 0.58f;
            float renderScale = system->modelScale * shrink;
            Vector3 scale = {renderScale, renderScale, renderScale};
            Vector3 renderPosition = drawPosition;
            renderPosition.y += deathProgress * 0.72f;
            unsigned char ghostAlpha = (unsigned char)((22.0f + damageStrength * 145.0f + deathProgress * 90.0f) *
                                                       alphaScale * flicker);
            unsigned char baseAlpha = (unsigned char)(255.0f * alphaScale * flicker);
            unsigned char redTint = (unsigned char)(255.0f - damageStrength * 45.0f);
            unsigned char greenTint = (unsigned char)(255.0f - damageStrength * 105.0f);

            Vector3 redPosition = Vector3Add(renderPosition,
                                             Vector3Scale(side, -offset));
            Vector3 bluePosition = Vector3Add(renderPosition,
                                              Vector3Scale(side, offset));
            redPosition.y += pulse * 0.012f + deathProgress * 0.09f;
            bluePosition.y -= pulse * 0.012f;

            DrawModelEx(system->model, redPosition, (Vector3){0, 1, 0},
                        yaw - damageStrength * 2.5f - deathProgress * 10.0f,
                        scale, (Color){255, 18, 58, ghostAlpha});
            DrawModelEx(system->model, bluePosition, (Vector3){0, 1, 0},
                        yaw + damageStrength * 2.5f + deathProgress * 10.0f,
                        scale, (Color){18, 205, 255, ghostAlpha});
            DrawModelEx(system->model, renderPosition, (Vector3){0, 1, 0}, yaw,
                        scale, (Color){redTint, greenTint, 255, baseAlpha});
        }
    }
}

int EnemySystemCapacity(void)
{
    return ENEMY_MAX_COUNT;
}

bool EnemyIsActive(const EnemySystem *system, int index)
{
    return system != NULL && index >= 0 && index < ENEMY_MAX_COUNT &&
           system->enemies[index].active && system->enemies[index].alive;
}

EnemyState EnemyGetState(const EnemySystem *system, int index)
{
    if (system == NULL || index < 0 || index >= ENEMY_MAX_COUNT)
        return ENEMY_STATE_PATROL;
    return system->enemies[index].state;
}

Vector3 EnemyGetPosition(const EnemySystem *system, int index)
{
    if (system == NULL || index < 0 || index >= ENEMY_MAX_COUNT)
        return (Vector3){0};
    return system->enemies[index].position;
}

BoundingBox EnemyGetBounds(const EnemySystem *system, int index)
{
    if (!EnemyIsActive(system, index))
        return (BoundingBox){0};

    const Enemy *enemy = &system->enemies[index];
    Vector3 position = enemy->position;
    if (system->modelLoaded)
    {
        float yaw = atan2f(enemy->facing.x, enemy->facing.z) * DEG2RAD +
                    ENEMY_MODEL_YAW_OFFSET_DEG * DEG2RAD;
        float cosine = fabsf(cosf(yaw));
        float sine = fabsf(sinf(yaw));
        float halfX = (system->modelBounds.max.x - system->modelBounds.min.x) * 0.5f;
        float halfZ = (system->modelBounds.max.z - system->modelBounds.min.z) * 0.5f;
        float extentX = (cosine * halfX + sine * halfZ) * system->modelScale;
        float extentZ = (sine * halfX + cosine * halfZ) * system->modelScale;
        float height = (system->modelBounds.max.y - system->modelBounds.min.y) * system->modelScale;
        return (BoundingBox){
            .min = {position.x - extentX, position.y, position.z - extentZ},
            .max = {position.x + extentX, position.y + height, position.z + extentZ}};
    }

    return (BoundingBox){
        .min = {position.x - 0.33f, position.y, position.z - 0.33f},
        .max = {position.x + 0.33f, position.y + 1.85f, position.z + 0.33f}};
}

unsigned int EnemyConsumeEvents(EnemySystem *system, int index)
{
    if (system == NULL || index < 0 || index >= ENEMY_MAX_COUNT)
        return 0;
    unsigned int events = system->enemies[index].pendingEvents;
    system->enemies[index].pendingEvents = 0;
    return events;
}

void EnemyApplyDamage(EnemySystem *system, int index, float damage)
{
    if (!EnemyIsActive(system, index) || damage <= 0.0f)
        return;

    Enemy *enemy = &system->enemies[index];
    enemy->health -= damage;
    enemy->lastDamageTime = GetTime();
    enemy->pendingEvents |= ENEMY_EVENT_DAMAGED;
    if (enemy->health <= 0.0f)
    {
        enemy->health = 0.0f;
        enemy->alive = false;
        enemy->pendingEvents |= ENEMY_EVENT_DIED;
        enemy->dying = true;
        enemy->despawning = true;
        enemy->despawnStartTime = GetTime();
        if (system->deathAnimation >= 0 && system->animationCount > 0)
        {
            enemy->animationIndex = system->deathAnimation;
            enemy->animationFrame = 0.0f;
            enemy->animationOneShot = true;
        }
        else
        {
            enemy->animationIndex = -1;
        }
    }
}

void EnemySystemUnload(EnemySystem *system)
{
    if (system == NULL || !system->initialized)
        return;

    if (system->modelLoaded)
        UnloadModel(system->model);
    if (system->animations != NULL)
        UnloadModelAnimations(system->animations, system->animationCount);
    *system = (EnemySystem){0};
}
