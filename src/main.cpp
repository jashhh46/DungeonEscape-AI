#include <SFML/Graphics.hpp>

#include "ai/behaviour_tree/BehaviourTree.hpp"
#include "ai/enemies/ArcherDecision.hpp"
#include "ai/enemies/ArcherCombat.hpp"
#include "ai/enemies/ArcherPathfinding.hpp"
#include "ai/enemies/SkeletonCombat.hpp"
#include "ai/behaviour_tree/EnemyContext.hpp"
#include "ai/navigation/GridCollision.hpp"
#include "ai/enemies/SkeletonDecision.hpp"
#include "ai/enemies/SkeletonPathfinding.hpp"
#include "ai/enemies/Patrol.hpp"
#include "ai/enemies/OgreDecision.hpp"
#include "ai/enemies/OgrePathfinding.hpp"
#include "ai/enemies/OgreCombat.hpp"
#include "ai/enemies/OgreAnimation.hpp"
#include "ai/enemies/OgrePhase.hpp"
#include "ai/enemies/OgreSummoning.hpp"
#include "ai/enemies/SummonedGoblinAI.hpp"
#include "player/PlayerAttack.hpp"
#include "game/EnemyHealth.hpp"
#include "player/PlayerCombat.hpp"
#include "game/GameSession.hpp"
#include "evaluation/EvaluationLogger.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <random>
#include <string>
#include <string_view>
#include <vector>

enum class TileType
{
	Floor,
	Wall
};

bool isWalkable(TileType tile)
{
	return tile == TileType::Floor;
}

void drawTextureRegion(sf::RenderTarget& target,
	const sf::Texture& texture,
	int sourceX, int sourceY, int sourceWidth, int sourceHeight,
	sf::Vector2f destination, float destinationWidth, float destinationHeight)
{
	sf::Sprite part(texture, sf::IntRect(
		{ sourceX, sourceY }, { sourceWidth, sourceHeight }));
	part.setPosition(destination);
	part.setScale({ destinationWidth / sourceWidth, destinationHeight / sourceHeight });
	target.draw(part);
}

template <typename Grid>
void drawConnectedWallTile(sf::RenderTarget& target,
	const sf::Texture& texture,
	const Grid& dungeon,
	int row,
	int column,
	sf::Vector2f position,
	float tileSize)
{
	constexpr int sideEdge = 4;
	constexpr int capHeight = 16;
	constexpr int bodyTop = 16;
	constexpr int bodyHeight = 76;
	constexpr int bottomCapTop = bodyTop + bodyHeight;

	const bool wallAbove = row > 0 && dungeon[row - 1][column] == TileType::Wall;
	const bool wallBelow = row + 1 < static_cast<int>(dungeon.size()) &&
		dungeon[row + 1][column] == TileType::Wall;
	const bool wallLeft = column > 0 && dungeon[row][column - 1] == TileType::Wall;
	const bool wallRight = column + 1 < static_cast<int>(dungeon[row].size()) &&
		dungeon[row][column + 1] == TileType::Wall;
	const bool topCap = !wallAbove;
	const bool bottomCap = !wallBelow;
	const bool leftEnd = !wallLeft;
	const bool rightEnd = !wallRight;

	const float insetTop = topCap ? static_cast<float>(capHeight) : 0.f;
	const float insetBottom = bottomCap ? static_cast<float>(capHeight) : 0.f;
	const float bodyDestinationY = position.y + insetTop;
	const float bodyDestinationHeight = tileSize - insetTop - insetBottom;

	// Fill the connected face from the brick area, without repeating its border bands.
	drawTextureRegion(target, texture, sideEdge, bodyTop,
		128 - sideEdge * 2, bodyHeight,
		{ position.x, bodyDestinationY }, tileSize, bodyDestinationHeight);

	if (leftEnd)
		drawTextureRegion(target, texture, 0, bodyTop, sideEdge, bodyHeight,
			position, static_cast<float>(sideEdge), bodyDestinationHeight);
	if (rightEnd)
		drawTextureRegion(target, texture, 128 - sideEdge, bodyTop, sideEdge, bodyHeight,
			{ position.x + tileSize - sideEdge, bodyDestinationY },
			static_cast<float>(sideEdge), bodyDestinationHeight);

	if (topCap)
	{
		drawTextureRegion(target, texture, sideEdge, 0, 128 - sideEdge * 2, capHeight,
			position, tileSize, static_cast<float>(capHeight));
		if (leftEnd)
			drawTextureRegion(target, texture, 0, 0, sideEdge, capHeight,
				position, static_cast<float>(sideEdge), static_cast<float>(capHeight));
		if (rightEnd)
			drawTextureRegion(target, texture, 128 - sideEdge, 0, sideEdge, capHeight,
				{ position.x + tileSize - sideEdge, position.y },
				static_cast<float>(sideEdge), static_cast<float>(capHeight));
	}
	if (bottomCap)
	{
		const sf::Vector2f bottomPosition{ position.x, position.y + tileSize - capHeight };
		drawTextureRegion(target, texture, sideEdge, bottomCapTop,
			128 - sideEdge * 2, capHeight, bottomPosition, tileSize,
			static_cast<float>(capHeight));
		if (leftEnd)
			drawTextureRegion(target, texture, 0, bottomCapTop, sideEdge, capHeight,
				bottomPosition, static_cast<float>(sideEdge), static_cast<float>(capHeight));
		if (rightEnd)
			drawTextureRegion(target, texture, 128 - sideEdge, bottomCapTop,
				sideEdge, capHeight,
				{ position.x + tileSize - sideEdge, bottomPosition.y },
				static_cast<float>(sideEdge), static_cast<float>(capHeight));
	}
}

struct GridCell
{
	int column;
	int row;
};

struct EnemySpawn
{
	std::string_view role;
	std::string_view idleSheet;
	GridCell cell;
	float scale;
};

struct EnemyVisual
{
	sf::Texture texture;
	sf::Sprite sprite;

	EnemyVisual() : sprite(texture) {}
};

constexpr float summonedGoblinColliderWidth = 22.f;
constexpr float summonedGoblinColliderHeight = 14.f;
constexpr float summonedGoblinScale = 0.6f;
constexpr float summonedCasterFrameSize = 313.5f;
constexpr std::array<std::string_view, 3> summonedGoblinRoles{
	"Melee Goblin A", "Melee Goblin B", "Goblin Caster"
};
constexpr std::array<std::string_view, 3> enemyInstanceIds{
	"skeleton_guard_1", "goblin_archer_1", "dungeon_ogre_1"
};
constexpr std::array<std::string_view, 3> summonedGoblinInstanceIds{
	"melee_goblin_a_1", "melee_goblin_b_1", "goblin_caster_1"
};

sf::IntRect summonedCasterFrameRect(int column, int row)
{
	constexpr int sheetSize = 1254;
	constexpr int frameCount = 4;
	const int left = static_cast<int>(std::lround(column *
		static_cast<float>(sheetSize) / frameCount));
	const int right = static_cast<int>(std::lround((column + 1) *
		static_cast<float>(sheetSize) / frameCount));
	const int top = static_cast<int>(std::lround(row *
		static_cast<float>(sheetSize) / frameCount));
	const int bottom = static_cast<int>(std::lround((row + 1) *
		static_cast<float>(sheetSize) / frameCount));
	return sf::IntRect({ left, top }, { right - left, bottom - top });
}

struct WorldProp
{
	sf::Sprite sprite;
	GridCell cell;
	sf::Vector2f groundPosition;
	float colliderWidth;
	float colliderHeight;
	bool blocksMovement;

	WorldProp(const sf::Texture& texture, sf::IntRect source, GridCell propCell, sf::Vector2f ground,
		float scale, float width, float height, bool solid)
		: sprite(texture, source), cell(propCell), groundPosition(ground), colliderWidth(width),
		  colliderHeight(height), blocksMovement(solid)
	{
		sprite.setOrigin({ source.size.x / 2.f, static_cast<float>(source.size.y) });
		sprite.setScale({ scale, scale });
		sprite.setPosition(groundPosition);
	}
};

bool footprintsOverlap(sf::Vector2f firstGround, float firstWidth, float firstHeight,
	sf::Vector2f secondGround, float secondWidth, float secondHeight)
{
	const float firstLeft = firstGround.x - firstWidth / 2.f;
	const float firstTop = firstGround.y - firstHeight;
	const float secondLeft = secondGround.x - secondWidth / 2.f;
	const float secondTop = secondGround.y - secondHeight;
	return firstLeft < secondLeft + secondWidth && firstLeft + firstWidth > secondLeft &&
		firstTop < secondTop + secondHeight && firstTop + firstHeight > secondTop;
}

int main()
{
	constexpr unsigned int windowWidth = 1024;
	constexpr unsigned int windowHeight = 768;
	constexpr int tileSize = 128;
	constexpr int tilesAcross = 28;
	constexpr int tilesDown = 16;
	constexpr int playerFrameSize = 256;
	constexpr int animationFrameCount = 4;
	constexpr float movementSpeed = 240.f;
	constexpr float idleFramesPerSecond = 3.f;
	constexpr float walkFramesPerSecond = 8.f;

	constexpr float playerColliderWidth = 48.f;
	constexpr float playerColliderHeight = 28.f;
	constexpr float playerColliderTopOffset = 90.f;
	constexpr float skeletonColliderWidth = 28.f;
	constexpr float skeletonColliderHeight = 18.f;
	constexpr std::array<float, 3> enemyFootWidths{
		skeletonColliderWidth, ai::archerFootWidth, ai::ogreFootWidth };
	constexpr std::array<float, 3> enemyFootHeights{
		skeletonColliderHeight, ai::archerFootHeight, ai::ogreFootHeight };
	constexpr float skeletonNavigationGroundOffset = 104.f;
	// Keep the Player's visible art inside the world without using padded art as the collider.
	constexpr float visibleLeftExtent = 88.f;
	constexpr float visibleRightExtent = 86.f;
	constexpr float visibleTopExtent = 71.f;
	constexpr float visibleBottomExtent = 115.f;
	constexpr float dungeonWorldWidth = static_cast<float>(tilesAcross * tileSize);
	constexpr float dungeonWorldHeight = static_cast<float>(tilesDown * tileSize);

	std::array<std::array<TileType, tilesAcross>, tilesDown> dungeon{};

	// Start with floor, then add the outer walls and two-room divider.
	for (int row = 0; row < tilesDown; ++row)
	{
		for (int column = 0; column < tilesAcross; ++column)
		{
			dungeon[row][column] = TileType::Floor;
			if (row == 0 || row == tilesDown - 1 || column == 0 || column == tilesAcross - 1)
				dungeon[row][column] = TileType::Wall;
		}
	}
	for (int row = 1; row < tilesDown - 1; ++row)
	{
		if (row >= 6 && row <= 9)
			continue;
		dungeon[row][13] = TileType::Wall;
		dungeon[row][14] = TileType::Wall;
	}

	constexpr GridCell playerSpawn{ 6, 9 };
	const auto cellCenter = [=](GridCell cell)
	{
		return sf::Vector2f{
			(static_cast<float>(cell.column) + 0.5f) * tileSize,
			(static_cast<float>(cell.row) + 0.5f) * tileSize
		};
	};
	const sf::Vector2f playerStartPosition = cellCenter(playerSpawn);
	const sf::Vector2f playerStartGround{
		playerStartPosition.x,
		playerStartPosition.y + playerColliderTopOffset + playerColliderHeight
	};
	if (!isWalkable(dungeon[playerSpawn.row][playerSpawn.column]) ||
		!ai::isFootprintClear(playerStartGround, playerColliderWidth, playerColliderHeight,
			dungeon, static_cast<float>(tileSize), [](TileType tile) { return isWalkable(tile); }))
	{
		std::cerr << "Player spawn is blocked.\n";
		return 1;
	}

	// Enemy spawn positions are stored as (column, row) tile cells.
	constexpr std::array<EnemySpawn, 3> enemySpawns = {{
		{ "Skeleton Guard", "Assets/characters/skeleton/skeleton_idle_sheet.png", { 10, 6 }, 0.8f },
		{ "Goblin Archer", "Assets/characters/archer/archer_idle_sheet.png", { 22, 4 }, 0.8f },
		{ "Dungeon Ogre", "Assets/characters/orc/orc_idle_sheet.png", { 19, 12 }, 1.05f }
	}};
	std::array<EnemyVisual, enemySpawns.size()> enemies;
	for (std::size_t i = 0; i < enemySpawns.size(); ++i)
	{
		const int column = enemySpawns[i].cell.column;
		const int row = enemySpawns[i].cell.row;
		if (column < 0 || column >= tilesAcross || row < 0 || row >= tilesDown ||
			!isWalkable(dungeon[row][column]))
		{
			std::cerr << "Enemy spawn is not on a walkable tile: " << enemySpawns[i].role << '\n';
			return 1;
		}
		const sf::Vector2f spawnPosition = cellCenter(enemySpawns[i].cell);
		const sf::Vector2f spawnGroundPosition{
			spawnPosition.x,
			spawnPosition.y + (244.f - 128.f) * enemySpawns[i].scale
		};
		if (!ai::isFootprintClear(spawnGroundPosition,
			skeletonColliderWidth * enemySpawns[i].scale,
			skeletonColliderHeight * enemySpawns[i].scale,
			dungeon, static_cast<float>(tileSize),
			[](TileType tile) { return isWalkable(tile); }))
		{
			std::cerr << "Enemy spawn footprint is blocked: " << enemySpawns[i].role << '\n';
			return 1;
		}

		if (!enemies[i].texture.loadFromFile(std::string(enemySpawns[i].idleSheet)))
		{
			std::cerr << "Could not load idle sheet for " << enemySpawns[i].role << ".\n";
			return 1;
		}
		enemies[i].texture.setSmooth(false);
		enemies[i].sprite.setTextureRect(sf::IntRect({ 0, 0 }, { playerFrameSize, playerFrameSize }));
		enemies[i].sprite.setOrigin({ playerFrameSize / 2.f, playerFrameSize / 2.f });
		enemies[i].sprite.setPosition(spawnPosition);
		enemies[i].sprite.setScale({ enemySpawns[i].scale, enemySpawns[i].scale });
	}

	sf::Texture skeletonWalkTexture;
	if (!skeletonWalkTexture.loadFromFile("Assets/characters/skeleton/skeleton_walk_sheet.png"))
	{
		std::cerr << "Could not load the Skeleton Guard walk spritesheet.\n";
		return 1;
	}
	skeletonWalkTexture.setSmooth(false);

	sf::Texture skeletonAttackTexture;
	if (!skeletonAttackTexture.loadFromFile("Assets/characters/skeleton/skeleton_attack_sheet.png"))
	{
		std::cerr << "Could not load the Skeleton Guard attack spritesheet.\n";
		return 1;
	}
	skeletonAttackTexture.setSmooth(false);

	sf::Texture archerWalkTexture;
	if (!archerWalkTexture.loadFromFile("Assets/characters/archer/archer_walk_sheet.png"))
	{
		std::cerr << "Could not load the Goblin Archer walk spritesheet.\n";
		return 1;
	}
	archerWalkTexture.setSmooth(false);

	sf::Texture archerAttackTexture;
	if (!archerAttackTexture.loadFromFile("Assets/characters/archer/archer_attack_sheet.png"))
	{
		std::cerr << "Could not load the Goblin Archer attack spritesheet.\n";
		return 1;
	}
	archerAttackTexture.setSmooth(false);

	sf::Texture ogreWalkTexture;
	if (!ogreWalkTexture.loadFromFile("Assets/characters/orc/orc_walk_sheet.png"))
	{
		std::cerr << "Could not load the Dungeon Ogre walk spritesheet.\n";
		return 1;
	}
	ogreWalkTexture.setSmooth(false);

	sf::Texture ogreAttackTexture;
	if (!ogreAttackTexture.loadFromFile("Assets/characters/orc/orc_attack_sheet.png"))
	{
		std::cerr << "Could not load the Dungeon Ogre attack spritesheet.\n";
		return 1;
	}
	ogreAttackTexture.setSmooth(false);

	sf::Texture summonedGoblinTexture;
	if (!summonedGoblinTexture.loadFromFile("Assets/characters/goblin/goblin_idle_sheet.png"))
	{
		std::cerr << "Could not load the summoned Goblin idle spritesheet.\n";
		return 1;
	}
	summonedGoblinTexture.setSmooth(false);

	sf::Texture goblinWalkTexture;
	sf::Texture goblinAttackTexture;
	if (!goblinWalkTexture.loadFromFile("Assets/characters/goblin/goblin_run_sheet.png") ||
		!goblinAttackTexture.loadFromFile("Assets/characters/goblin/goblin_attack_sheet.png"))
	{
		std::cerr << "Could not load summoned Goblin animation sheets.\n";
		return 1;
	}
	goblinWalkTexture.setSmooth(false);
	goblinAttackTexture.setSmooth(false);

	sf::Texture goblinCasterIdleTexture;
	sf::Texture goblinCasterWalkTexture;
	sf::Texture goblinCasterAttackTexture;
	sf::Texture goblinCasterHurtTexture;
	if (!goblinCasterIdleTexture.loadFromFile(
		"Assets/characters/goblin caster/0e8e30ed-dc5f-416a-a963-075832e79f7e.png") ||
		!goblinCasterWalkTexture.loadFromFile(
		"Assets/characters/goblin caster/b679a46c-7fac-4bc9-96fe-87443f53576b.png") ||
		!goblinCasterAttackTexture.loadFromFile(
		"Assets/characters/goblin caster/ad232943-6da9-4e77-9dc9-ae91d248845d.png") ||
		!goblinCasterHurtTexture.loadFromFile(
		"Assets/characters/goblin caster/7093f925-90af-48c7-b716-332ecb2a051a.png"))
	{
		std::cerr << "Could not load Goblin Caster sheets.\n";
		return 1;
	}
	goblinCasterIdleTexture.setSmooth(false);
	goblinCasterWalkTexture.setSmooth(false);
	goblinCasterAttackTexture.setSmooth(false);
	goblinCasterHurtTexture.setSmooth(false);

	sf::Texture goblinChargeTexture;
	sf::Texture fireballTexture;
	if (!goblinChargeTexture.loadFromFile("Assets/vfx/vfx_levelup.png") ||
		!fireballTexture.loadFromFile("Assets/vfx/vfx_fire.png"))
	{
		std::cerr << "Could not load Goblin Caster effects.\n";
		return 1;
	}
	goblinChargeTexture.setSmooth(false);
	fireballTexture.setSmooth(false);

	sf::Texture floorTexture;
	if (!floorTexture.loadFromFile("Assets/tileset/floor_plain.png"))
	{
		std::cerr << "Could not load the dungeon floor tile.\n";
		return 1;
	}
	floorTexture.setSmooth(false);

	sf::Texture wallTexture;
	if (!wallTexture.loadFromFile("Assets/tileset/wall_a.png"))
	{
		std::cerr << "Could not load the wall tile.\n";
		return 1;
	}
	wallTexture.setSmooth(false);

	sf::Texture propsTexture;
	if (!propsTexture.loadFromFile("Assets/tileset/environment/props.png"))
	{
		std::cerr << "Could not load the dungeon prop atlas.\n";
		return 1;
	}
	propsTexture.setSmooth(false);

	sf::Texture props2bTexture;
	if (!props2bTexture.loadFromFile("Assets/tileset/environment/props2b.png"))
	{
		std::cerr << "Could not load the secondary dungeon prop atlas.\n";
		return 1;
	}
	props2bTexture.setSmooth(false);

	// Props use atlas cutouts, with their visible base aligned to this ground point.
	std::vector<WorldProp> props;
	const auto propGround = [=](GridCell cell)
	{
		return sf::Vector2f{
			(static_cast<float>(cell.column) + 0.5f) * tileSize,
			static_cast<float>(cell.row * tileSize) + 116.f
		};
	};
	const auto addProp = [&](const sf::Texture& texture, sf::IntRect source,
		GridCell cell, float scale, float colliderWidth, float colliderHeight, bool solid)
	{
		props.emplace_back(texture, source, cell, propGround(cell), scale,
			colliderWidth, colliderHeight, solid);
	};
	// Solid props form small clusters; all cells stay floor for navigation.
	addProp(propsTexture, sf::IntRect({ 732, 108 }, { 172, 212 }), { 4, 4 }, 0.48f, 66.f, 24.f, true); // crate
	addProp(propsTexture, sf::IntRect({ 436, 76 }, { 180, 236 }), { 5, 4 }, 0.43f, 58.f, 24.f, true); // barrel
	addProp(props2bTexture, sf::IntRect({ 440, 656 }, { 156, 164 }), { 10, 12 }, 0.50f, 54.f, 22.f, true); // broken column
	addProp(propsTexture, sf::IntRect({ 728, 436 }, { 180, 184 }), { 11, 11 }, 0.42f, 46.f, 20.f, true); // pot
	addProp(propsTexture, sf::IntRect({ 732, 108 }, { 172, 212 }), { 17, 4 }, 0.48f, 66.f, 24.f, true); // crate
	addProp(propsTexture, sf::IntRect({ 436, 76 }, { 180, 236 }), { 18, 4 }, 0.43f, 58.f, 24.f, true); // barrel
	addProp(props2bTexture, sf::IntRect({ 440, 656 }, { 156, 164 }), { 16, 11 }, 0.50f, 54.f, 22.f, true); // broken column
	addProp(propsTexture, sf::IntRect({ 728, 436 }, { 180, 184 }), { 23, 11 }, 0.42f, 46.f, 20.f, true); // pot

	// These atlas regions are transparent skull and bone piles, without tile backgrounds.
	constexpr sf::IntRect skullPileRect({ 364, 424 }, { 252, 196 });
	constexpr sf::IntRect bonePileRect({ 216, 704 }, { 188, 100 });
	constexpr unsigned int decorationSeed = 0xD06E5EED;
	constexpr int decorationCount = 52;
	std::mt19937 decorationRandom(decorationSeed);
	std::uniform_int_distribution<int> offsetInCluster(-1, 1);
	std::uniform_int_distribution<int> decorationKind(0, 99);
	std::uniform_real_distribution<float> horizontalJitter(-42.f, 42.f);
	std::uniform_real_distribution<float> verticalJitter(-28.f, 28.f);
	std::uniform_real_distribution<float> boneScale(0.28f, 0.48f);
	std::uniform_real_distribution<float> skullScale(0.20f, 0.34f);
	std::uniform_real_distribution<float> rotation(-180.f, 180.f);
	std::array<std::array<int, tilesAcross>, tilesDown> decorationsPerCell{};

	const auto decorationCellAllowed = [&](GridCell cell)
	{
		if (cell.column <= 0 || cell.column >= tilesAcross - 1 ||
			cell.row <= 0 || cell.row >= tilesDown - 1 ||
			!isWalkable(dungeon[cell.row][cell.column]))
			return false;
		if (cell.column >= 13 && cell.column <= 14 && cell.row >= 6 && cell.row <= 9)
			return false;

		// Keep a clear tile around every spawn so decorative art does not cover characters.
		if (std::abs(cell.column - playerSpawn.column) <= 1 &&
			std::abs(cell.row - playerSpawn.row) <= 1)
			return false;
		for (const EnemySpawn& spawn : enemySpawns)
		{
			if (std::abs(cell.column - spawn.cell.column) <= 1 &&
				std::abs(cell.row - spawn.cell.row) <= 1)
				return false;
		}
		for (const WorldProp& prop : props)
		{
			if (prop.blocksMovement && prop.cell.column == cell.column && prop.cell.row == cell.row)
				return false;
		}
		return decorationsPerCell[cell.row][cell.column] < 3;
	};

	const auto addRandomDecoration = [&](GridCell cell)
	{
		const bool useSkullPile = decorationKind(decorationRandom) < 45;
		const sf::Texture& texture = useSkullPile ? propsTexture : props2bTexture;
		const sf::IntRect source = useSkullPile ? skullPileRect : bonePileRect;
		const float scale = useSkullPile ? skullScale(decorationRandom) : boneScale(decorationRandom);
		const sf::Vector2f center = cellCenter(cell);
		const sf::Vector2f ground{
			center.x + horizontalJitter(decorationRandom),
			static_cast<float>(cell.row * tileSize) + 92.f + verticalJitter(decorationRandom)
		};
		props.emplace_back(texture, source, cell, ground, scale, 0.f, 0.f, false);
		props.back().sprite.setRotation(sf::degrees(rotation(decorationRandom)));
		++decorationsPerCell[cell.row][cell.column];
	};

	// Cluster around room edges and the solid prop groups, then fill the open floor sparsely.
	constexpr std::array<GridCell, 8> clusterAnchors = {{
		{ 4, 4 }, { 10, 12 }, { 1, 1 }, { 11, 13 },
		{ 17, 4 }, { 16, 11 }, { 26, 1 }, { 26, 13 }
	}};
	int decorationPlaced = 0;
	for (const GridCell anchor : clusterAnchors)
	{
		int clusterPlaced = 0;
		for (int attempt = 0; attempt < 100 && clusterPlaced < 4; ++attempt)
		{
			const GridCell cell{
				anchor.column + offsetInCluster(decorationRandom),
				anchor.row + offsetInCluster(decorationRandom)
			};
			if (!decorationCellAllowed(cell))
				continue;
			addRandomDecoration(cell);
			++clusterPlaced;
			++decorationPlaced;
		}
	}
	std::uniform_int_distribution<int> randomColumn(1, tilesAcross - 2);
	std::uniform_int_distribution<int> randomRow(1, tilesDown - 2);
	for (int attempt = 0; attempt < 4000 && decorationPlaced < decorationCount; ++attempt)
	{
		const GridCell cell{ randomColumn(decorationRandom), randomRow(decorationRandom) };
		if (!decorationCellAllowed(cell))
			continue;
		addRandomDecoration(cell);
		++decorationPlaced;
	}
	if (decorationPlaced != decorationCount)
	{
		std::cerr << "Could not place the full set of remains decorations.\n";
		return 1;
	}

	const auto propCollisionFree = [&](sf::Vector2f ground, float width, float height)
	{
		for (const WorldProp& prop : props)
		{
			if (prop.blocksMovement && footprintsOverlap(ground, width, height,
				prop.groundPosition, prop.colliderWidth, prop.colliderHeight))
				return false;
		}
		return true;
	};
	if (!propCollisionFree(playerStartGround, playerColliderWidth, playerColliderHeight))
	{
		std::cerr << "A solid prop overlaps the Player spawn.\n";
		return 1;
	}
	for (const EnemySpawn& spawn : enemySpawns)
	{
		const sf::Vector2f center = cellCenter(spawn.cell);
		const sf::Vector2f ground{ center.x, center.y + (244.f - 128.f) * spawn.scale };
		if (!propCollisionFree(ground, skeletonColliderWidth * spawn.scale,
			skeletonColliderHeight * spawn.scale))
		{
			std::cerr << "A solid prop overlaps an enemy spawn: " << spawn.role << '\n';
			return 1;
		}
	}
	for (int row = 6; row <= 9; ++row)
	{
		for (int column : { 13, 14 })
		{
			const sf::Vector2f passageGround{
				(static_cast<float>(column) + 0.5f) * tileSize,
				static_cast<float>(row * tileSize) + 104.f
			};
			if (!propCollisionFree(passageGround, 1.f, 1.f))
			{
				std::cerr << "A solid prop blocks the central passage.\n";
				return 1;
			}
		}
	}

	sf::Texture playerIdleTexture;
	if (!playerIdleTexture.loadFromFile("Assets/characters/boss/boss_idle_sheet.png"))
	{
		std::cerr << "Could not load the Player idle appearance sheet.\n";
		return 1;
	}
	playerIdleTexture.setSmooth(false);

	sf::Texture playerWalkTexture;
	if (!playerWalkTexture.loadFromFile("Assets/characters/boss/boss_walk_sheet.png"))
	{
		std::cerr << "Could not load the Player walk appearance sheet.\n";
		return 1;
	}
	playerWalkTexture.setSmooth(false);

	sf::Texture playerAttackTexture;
	if (!playerAttackTexture.loadFromFile("Assets/characters/boss/boss_attack_sheet.png"))
	{
		std::cerr << "Could not load the Player attack spritesheet.\n";
		return 1;
	}
	playerAttackTexture.setSmooth(false);

	// The Player uses the supplied character sheets for appearance only.
	// Their rows face down, up, left, and right; frames are 256x256.
	sf::Sprite player(playerIdleTexture, sf::IntRect({ 0, 0 }, { playerFrameSize, playerFrameSize }));
	player.setOrigin({ playerFrameSize / 2.f, playerFrameSize / 2.f });
	player.setPosition(playerStartPosition);
	ai::PlayerAttackState playerAttackState;

	// The first enemy is the Skeleton Guard; its context and tree belong to this instance.
	ai::EnemyContext skeletonContext;
	skeletonContext.detectionRange = 375.f;
	skeletonContext.attackRange = 60.f;
	skeletonContext.attackRangeBuffer = 10.f;
	skeletonContext.moveSpeed = ai::skeletonMoveSpeed;
	ai::BehaviourTree skeletonTree;
	ai::buildSkeletonBehaviourTree(skeletonTree);
	ai::SkeletonAttackState skeletonAttack;
	std::uint64_t skeletonAttackId = 0;
	std::uint64_t playerAttackId = 0;
	ai::PlayerHealth playerHealth;
	ai::GameSessionState gameSession;
	evaluation::EvaluationLogger evaluationLogger;
	double evaluationTimeSeconds = 0.0;
	std::array<ai::EnemyHealth, enemySpawns.size()> enemyHealth{
		ai::EnemyHealth{ 45 }, ai::EnemyHealth{ 35 }, ai::EnemyHealth{ 100 }
	};
	evaluationLogger.beginTrial(0.0, playerHealth.current, enemyHealth.size());

	// Archer AI is separate from the Skeleton's decision tree and state.
	ai::EnemyContext archerContext;
	archerContext.detectionRange = 600.f;
	archerContext.moveSpeed = 120.f;
	ai::BehaviourTree archerTree;
	ai::buildArcherBehaviourTree(archerTree);
	ai::ArcherPathState archerPathState;
	ai::PatrolState archerPatrolState;
	ai::ArcherAttackState archerAttackState;
	ai::ArcherDesperationState archerDesperationState;
	std::vector<ai::ArcherProjectile> archerProjectiles;
	sf::RectangleShape arrowVisual({ 24.f, 4.f });
	arrowVisual.setOrigin({ 12.f, 2.f });
	arrowVisual.setFillColor(sf::Color(210, 180, 115));

	// The Ogre uses its own decision context and tree.
	ai::EnemyContext ogreContext;
	ogreContext.detectionRange = 450.f;
	ogreContext.attackRange = 85.f;
	ogreContext.moveSpeed = 65.f;
	ogreContext.enemyPosition = cellCenter(enemySpawns[2].cell);
	ogreContext.enemyPosition.y += (244.f - playerFrameSize / 2.f) * 1.05f;
	ai::BehaviourTree ogreTree;
	ai::buildOgreBehaviourTree(ogreTree);
	ai::OgrePathState ogrePathState;
	ai::PatrolState ogrePatrolState;
	ai::OgreCombatState ogreCombatState;
	std::uint64_t ogreAttackId = 0;
	ai::OgrePhaseState ogrePhaseState;
	ai::resetOgrePhase(ogrePhaseState, ogreContext);
	ai::OgreSummonState ogreSummonState;
	std::array<ai::EnemyHealth, 3> summonedGoblinHealth{
		ai::EnemyHealth{ 0 }, ai::EnemyHealth{ 0 }, ai::EnemyHealth{ 0 }
	};
	std::array<sf::Vector2f, 3> summonedGoblinGround{};
	std::vector<sf::Sprite> summonedGoblinSprites;
	summonedGoblinSprites.reserve(summonedGoblinHealth.size());
	std::array<ai::EnemyContext, 3> summonedGoblinContexts{};
	std::array<ai::BehaviourTree, 3> summonedGoblinTrees;
	std::array<ai::SkeletonPathState, 2> summonedMeleePaths{};
	ai::ArcherPathState summonedCasterPath{};
	std::array<ai::SummonedMeleeAttackState, 2> summonedMeleeAttacks{};
	std::array<std::uint64_t, 2> summonedMeleeAttackIds{};
	ai::SummonedCasterState summonedCasterState{};
	ai::SummonedCasterHurtState summonedCasterHurtState{};
	ai::SummonedPlayerVelocityState summonedPlayerVelocityState{};
	std::vector<ai::SummonedFireball> summonedFireballs;
	std::array<float, 3> summonedAnimationTimes{};
	std::array<int, 3> summonedFacingRows{};
	for (std::size_t i = 0; i < 2; ++i)
		ai::buildSummonedMeleeGoblinTree(summonedGoblinTrees[i]);
	ai::buildSummonedCasterTree(summonedGoblinTrees[2]);
	sf::CircleShape summoningCircle(ai::ogreSummonCircleRadius, 48);
	summoningCircle.setOrigin({ ai::ogreSummonCircleRadius,
		ai::ogreSummonCircleRadius });
	summoningCircle.setFillColor(sf::Color(5, 2, 12, 235));
	summoningCircle.setOutlineColor(sf::Color(155, 65, 220, 255));
	summoningCircle.setOutlineThickness(8.f);
	summoningCircle.setScale({ 1.2f, 1.2f });

	sf::Font uiFont;
	const bool uiFontLoaded = uiFont.openFromFile("C:/Windows/Fonts/arial.ttf");
	sf::Text healthLabel(uiFont, "Player HP: 100 / 100", 22);
	healthLabel.setFillColor(sf::Color::White);

	sf::Sprite floorTile(floorTexture);

	sf::RenderWindow window(sf::VideoMode({ windowWidth, windowHeight }), "Dungeon Escape");
	window.setFramerateLimit(60);
	window.setKeyRepeatEnabled(false);
	sf::View camera(sf::FloatRect({ 0.f, 0.f },
		{ static_cast<float>(windowWidth), static_cast<float>(windowHeight) }));

	auto canOccupy = [&](sf::Vector2f playerPosition)
	{
		// Keep visible Player art inside the dungeon; collision uses only the foot box.
		if (playerPosition.x < visibleLeftExtent ||
			playerPosition.x > dungeonWorldWidth - visibleRightExtent ||
			playerPosition.y < visibleTopExtent ||
			playerPosition.y > dungeonWorldHeight - visibleBottomExtent)
			return false;

		const sf::Vector2f groundPosition{
			playerPosition.x,
			playerPosition.y + playerColliderTopOffset + playerColliderHeight
		};
		if (!ai::isFootprintClear(groundPosition,
			playerColliderWidth, playerColliderHeight, dungeon,
			static_cast<float>(tileSize), [](TileType tile) { return isWalkable(tile); }))
			return false;
		return propCollisionFree(groundPosition, playerColliderWidth, playerColliderHeight);
	};
	const auto summonedGoblinCanOccupy = [&](const sf::Vector2f& groundPosition)
	{
		return ai::isFootprintClear(groundPosition, summonedGoblinColliderWidth,
			summonedGoblinColliderHeight, dungeon, static_cast<float>(tileSize),
			[](TileType tile) { return isWalkable(tile); }) &&
			propCollisionFree(groundPosition, summonedGoblinColliderWidth,
				summonedGoblinColliderHeight);
	};
	const auto summonedGoblinCellWalkable = [&](ai::GridCell cell)
	{
		const sf::Vector2f ground{
			(static_cast<float>(cell.column) + 0.5f) * tileSize,
			static_cast<float>(cell.row * tileSize) + 104.f
		};
		return summonedGoblinCanOccupy(ground);
	};
	const auto skeletonCanOccupy = [&](const sf::Vector2f& groundPosition)
	{
		return ai::isFootprintClear(groundPosition,
			skeletonColliderWidth, skeletonColliderHeight, dungeon,
			static_cast<float>(tileSize), [](TileType tile) { return isWalkable(tile); }) &&
			propCollisionFree(groundPosition, skeletonColliderWidth, skeletonColliderHeight);
	};
	const auto skeletonCellWalkable = [&](ai::GridCell cell)
	{
		const sf::Vector2f ground = ai::gridCellWaypoint(
			cell, static_cast<float>(tileSize), skeletonNavigationGroundOffset);
		return skeletonCanOccupy(ground);
	};
	const auto archerCanOccupy = [&](const sf::Vector2f& groundPosition)
	{
		return ai::isFootprintClear(groundPosition, ai::archerFootWidth,
			ai::archerFootHeight, dungeon, static_cast<float>(tileSize),
			[](TileType tile) { return isWalkable(tile); }) &&
			propCollisionFree(groundPosition, ai::archerFootWidth, ai::archerFootHeight);
	};
	const auto archerCellWalkable = [&](ai::GridCell cell)
	{
		const sf::Vector2f ground = ai::gridCellWaypoint(cell,
			static_cast<float>(tileSize), ai::archerNavigationGroundOffset);
		return archerCanOccupy(ground);
	};
	const auto archerRayCanOccupy = [&](const sf::Vector2f& groundPosition)
	{
		return ai::isFootprintClear(groundPosition, 1.f, 1.f, dungeon,
			static_cast<float>(tileSize), [](TileType tile) { return isWalkable(tile); }) &&
			propCollisionFree(groundPosition, 1.f, 1.f);
	};
	const auto arrowCanOccupy = [&](const sf::Vector2f& center)
	{
		constexpr float arrowWidth = 12.f;
		constexpr float arrowHeight = 6.f;
		const sf::Vector2f ground{ center.x, center.y + arrowHeight / 2.f };
		return ai::isFootprintClear(ground, arrowWidth, arrowHeight, dungeon,
			static_cast<float>(tileSize), [](TileType tile) { return isWalkable(tile); }) &&
			propCollisionFree(ground, arrowWidth, arrowHeight);
	};
	const auto ogreRayCanOccupy = [&](const sf::Vector2f& groundPosition)
	{
		return ai::isFootprintClear(groundPosition, 1.f, 1.f, dungeon,
			static_cast<float>(tileSize), [](TileType tile) { return isWalkable(tile); }) &&
			propCollisionFree(groundPosition, 1.f, 1.f);
	};
	const auto ogreCanOccupy = [&](const sf::Vector2f& groundPosition)
	{
		return ai::isFootprintClear(groundPosition, ai::ogreFootWidth,
			ai::ogreFootHeight, dungeon, static_cast<float>(tileSize),
			[](TileType tile) { return isWalkable(tile); }) &&
			propCollisionFree(groundPosition, ai::ogreFootWidth, ai::ogreFootHeight);
	};
	const auto ogreCellWalkable = [&](ai::GridCell cell)
	{
		const sf::Vector2f ground = ai::gridCellWaypoint(cell,
			static_cast<float>(tileSize), ai::ogreNavigationGroundOffset);
		return ogreCanOccupy(ground);
	};
	const std::array<ai::GridCell, 3> skeletonPatrolPoints{{
		{ 10, 7 }, { 11, 7 }, { 11, 6 }
	}};
	const std::array<ai::GridCell, 3> archerPatrolPoints{{
		{ 22, 5 }, { 23, 5 }, { 22, 4 }
	}};
	const std::array<ai::GridCell, 3> ogrePatrolPoints{{
		{ 19, 13 }, { 20, 13 }, { 20, 12 }
	}};
	const auto patrolRouteIsWalkable = [](const auto& route, const auto& isWalkableCell)
	{
		return std::all_of(route.begin(), route.end(), isWalkableCell);
	};
	const auto patrolRouteIsConnected = [&](const auto& route, const auto& cellWalkable)
	{
		for (std::size_t i = 0; i < route.size(); ++i)
		{
			const auto path = ai::findAStarPath(route[i], route[(i + 1) % route.size()],
				dungeon, cellWalkable);
			if (path.empty() || !ai::isPathValid(path, cellWalkable))
				return false;
		}
		return true;
	};
	if (!patrolRouteIsWalkable(skeletonPatrolPoints, skeletonCellWalkable) ||
		!patrolRouteIsWalkable(archerPatrolPoints, archerCellWalkable) ||
		!patrolRouteIsWalkable(ogrePatrolPoints, ogreCellWalkable) ||
		!patrolRouteIsConnected(skeletonPatrolPoints, skeletonCellWalkable) ||
		!patrolRouteIsConnected(archerPatrolPoints, archerCellWalkable) ||
		!patrolRouteIsConnected(ogrePatrolPoints, ogreCellWalkable))
	{
		std::cerr << "An enemy patrol point is blocked by the dungeon or a prop.\n";
		return 1;
	}
	archerPatrolState.route.assign(archerPatrolPoints.begin(), archerPatrolPoints.end());
	ogrePatrolState.route.assign(ogrePatrolPoints.begin(), ogrePatrolPoints.end());

	sf::RectangleShape hudPanel({ 310.f, 92.f });
	hudPanel.setPosition({ 16.f, 16.f });
	hudPanel.setFillColor(sf::Color(15, 15, 24, 220));
	hudPanel.setOutlineColor(sf::Color(190, 170, 125));
	hudPanel.setOutlineThickness(2.f);
	healthLabel.setPosition({ 26.f, 20.f });
	sf::RectangleShape healthBarBackground({ 280.f, 24.f });
	healthBarBackground.setPosition({ 26.f, 58.f });
	healthBarBackground.setFillColor(sf::Color(65, 30, 35));
	sf::RectangleShape healthBar({ 280.f, 24.f });
	healthBar.setPosition({ 26.f, 58.f });
	healthBar.setFillColor(sf::Color(80, 190, 95));
	std::array<sf::RectangleShape, enemySpawns.size()> enemyHealthBackgrounds;
	std::array<sf::RectangleShape, enemySpawns.size()> enemyHealthBars;
	for (std::size_t i = 0; i < enemySpawns.size(); ++i)
	{
		enemyHealthBackgrounds[i].setSize({ 64.f, 7.f });
		enemyHealthBackgrounds[i].setFillColor(sf::Color(40, 20, 20));
		enemyHealthBars[i].setSize({ 64.f, 7.f });
		enemyHealthBars[i].setFillColor(sf::Color(210, 55, 50));
	}
	sf::Text gameOverTitle(uiFont, "GAME OVER", 64);
	gameOverTitle.setFillColor(sf::Color(235, 80, 70));
	gameOverTitle.setPosition({ 350.f, 315.f });
	sf::Text victoryTitle(uiFont, "DUNGEON CLEARED!", 58);
	victoryTitle.setFillColor(sf::Color(235, 210, 120));
	victoryTitle.setPosition({ 275.f, 315.f });
	sf::Text restartPrompt(uiFont, "Press R to Restart", 28);
	restartPrompt.setFillColor(sf::Color::White);
	restartPrompt.setPosition({ 365.f, 405.f });
	bool defeatReported = false;

	sf::Clock deltaClock;
	float animationTime = 0.f;
	int facingRow = 0;
	float skeletonAnimationTime = 0.f;
	int skeletonFacingRow = 0;
	ai::SkeletonPathState skeletonPathState;
	ai::PatrolState skeletonPatrolState;
	skeletonPatrolState.route.assign(skeletonPatrolPoints.begin(), skeletonPatrolPoints.end());
	float archerAnimationTime = 0.f;
	int archerFacingRow = 0;
	ai::OgreAnimationState ogreAnimationState;
	const bool traceOgreFrames = std::getenv("DUNGEONESCAPE_OGRE_TRACE") != nullptr;
	ai::OgreFrameSample previousOgreFrame{};
	bool hasPreviousOgreFrame = false;
	const auto resetGameSession = [&]
	{
		evaluationLogger.startNewTrial(evaluationTimeSeconds,
			ai::PlayerHealth::maximum, enemyHealth.size());
		evaluationTimeSeconds = 0.0;
		gameSession.restart(playerHealth, enemyHealth, summonedGoblinHealth);
		player.setPosition(playerStartPosition);
		player.setTexture(playerIdleTexture);
		player.setTextureRect(sf::IntRect({ 0, 0 }, { playerFrameSize, playerFrameSize }));
		playerAttackState = {};
		playerAttackId = 0;
		animationTime = 0.f;
		facingRow = 0;

		for (std::size_t i = 0; i < enemies.size(); ++i)
		{
			enemies[i].sprite.setTexture(enemies[i].texture);
			enemies[i].sprite.setTextureRect(sf::IntRect(
				{ 0, 0 }, { playerFrameSize, playerFrameSize }));
			enemies[i].sprite.setPosition(cellCenter(enemySpawns[i].cell));
			enemies[i].sprite.setScale({ enemySpawns[i].scale, enemySpawns[i].scale });
		}

		skeletonContext = {};
		skeletonContext.detectionRange = 375.f;
		skeletonContext.attackRange = 60.f;
		skeletonContext.attackRangeBuffer = 10.f;
		skeletonContext.moveSpeed = ai::skeletonMoveSpeed;
		skeletonContext.enemyPosition = enemies[0].sprite.getTransform().transformPoint(
			{ playerFrameSize / 2.f, 244.f });
		skeletonContext.playerPosition = playerStartGround;
		ai::buildSkeletonBehaviourTree(skeletonTree);
		skeletonAttack = {};
		skeletonAttackId = 0;
		skeletonPathState = {};
		skeletonPatrolState = {};
		skeletonPatrolState.route.assign(skeletonPatrolPoints.begin(), skeletonPatrolPoints.end());
		skeletonAnimationTime = 0.f;
		skeletonFacingRow = 0;

		archerContext = {};
		archerContext.detectionRange = 600.f;
		archerContext.moveSpeed = 120.f;
		archerContext.enemyPosition = enemies[1].sprite.getTransform().transformPoint(
			{ playerFrameSize / 2.f, 244.f });
		archerContext.playerPosition = playerStartGround;
		ai::buildArcherBehaviourTree(archerTree);
		archerPathState = {};
		archerPatrolState = {};
		archerPatrolState.route.assign(archerPatrolPoints.begin(), archerPatrolPoints.end());
		archerAttackState = {};
		archerDesperationState = {};
		archerProjectiles.clear();
		archerAnimationTime = 0.f;
		archerFacingRow = 0;

		ogreContext = {};
		ai::resetOgrePhase(ogrePhaseState, ogreContext);
		ogreContext.attackRange = 85.f;
		ogreContext.enemyPosition = cellCenter(enemySpawns[2].cell);
		ogreContext.enemyPosition.y += (244.f - playerFrameSize / 2.f) * 1.05f;
		ogreContext.playerPosition = playerStartGround;
		ai::buildOgreBehaviourTree(ogreTree);
		ogrePathState = {};
		ogrePatrolState = {};
		ogrePatrolState.route.assign(ogrePatrolPoints.begin(), ogrePatrolPoints.end());
		ogreCombatState = {};
		ogreAttackId = 0;
		ogreAnimationState = {};
		hasPreviousOgreFrame = false;
		ogreSummonState = {};
		ogreContext.summonAvailable = false;
		summonedGoblinGround = {};
		summonedGoblinSprites.clear();
		summonedGoblinContexts = {};
		for (std::size_t i = 0; i < 2; ++i)
			ai::buildSummonedMeleeGoblinTree(summonedGoblinTrees[i]);
		ai::buildSummonedCasterTree(summonedGoblinTrees[2]);
		summonedMeleePaths = {};
		summonedCasterPath = {};
		summonedMeleeAttacks = {};
		summonedMeleeAttackIds = {};
		summonedCasterState = {};
		summonedCasterHurtState = {};
		summonedPlayerVelocityState = {};
		summonedFireballs.clear();
		summonedAnimationTimes = {};
		summonedFacingRows = {};

		defeatReported = false;
		sf::Vector2f cameraCenter = playerStartPosition;
		const sf::Vector2f viewSize = camera.getSize();
		cameraCenter.x = std::clamp(cameraCenter.x, viewSize.x / 2.f,
			dungeonWorldWidth - viewSize.x / 2.f);
		cameraCenter.y = std::clamp(cameraCenter.y, viewSize.y / 2.f,
			dungeonWorldHeight - viewSize.y / 2.f);
		camera.setCenter(cameraCenter);
		window.setView(camera);
		deltaClock.restart();
	};

	while (window.isOpen())
	{
		bool restartPressed = false;
		while (const std::optional event = window.pollEvent())
		{
			if (event->is<sf::Event::Closed>())
				window.close();
			if (const auto* keyPressed = event->getIf<sf::Event::KeyPressed>())
			{
				if (gameSession.isPaused() && keyPressed->code == sf::Keyboard::Key::R)
					restartPressed = true;
				if (!gameSession.isPaused() && keyPressed->code == sf::Keyboard::Key::Space &&
					playerHealth.current > 0 && ai::pressPlayerAttack(playerAttackState, facingRow))
					playerAttackId = evaluationLogger.recordCombat(evaluationTimeSeconds,
						"Player", "player_attack_attempt", 0.f, false, "player");
			}
			if (const auto* keyReleased = event->getIf<sf::Event::KeyReleased>())
			{
				if (keyReleased->code == sf::Keyboard::Key::Space)
					ai::releasePlayerAttack(playerAttackState);
			}
		}
		if (!window.isOpen())
			break;
		if (gameSession.isPaused())
		{
			if (gameSession.canRestart(restartPressed))
			{
				resetGameSession();
				continue;
			}

			deltaClock.restart();
			window.setView(window.getDefaultView());
			window.clear(sf::Color(12, 12, 20));
			if (uiFontLoaded)
			{
				window.draw(gameSession.gameOver ? gameOverTitle : victoryTitle);
				window.draw(restartPrompt);
			}
			window.display();
			continue;
		}

		const float deltaTime = std::min(deltaClock.restart().asSeconds(), 0.1f);
		evaluationTimeSeconds += deltaTime;
		sf::Vector2f direction{};
		if (playerHealth.current > 0 && !playerAttackState.animationActive &&
			sf::Keyboard::isKeyPressed(sf::Keyboard::Key::W))
			direction.y -= 1.f;
		if (playerHealth.current > 0 && !playerAttackState.animationActive &&
			sf::Keyboard::isKeyPressed(sf::Keyboard::Key::S))
			direction.y += 1.f;
		if (playerHealth.current > 0 && !playerAttackState.animationActive &&
			sf::Keyboard::isKeyPressed(sf::Keyboard::Key::A))
			direction.x -= 1.f;
		if (playerHealth.current > 0 && !playerAttackState.animationActive &&
			sf::Keyboard::isKeyPressed(sf::Keyboard::Key::D))
			direction.x += 1.f;

		const float directionLength = std::sqrt(direction.x * direction.x + direction.y * direction.y);
		const bool hasInput = directionLength > 0.f;
		if (hasInput)
		{
			direction /= directionLength;

			if (std::abs(direction.x) > std::abs(direction.y))
				facingRow = direction.x > 0.f ? 3 : 2;
			else
				facingRow = direction.y > 0.f ? 0 : 1;
		}

		const sf::Vector2f oldPosition = player.getPosition();
		sf::Vector2f newPosition = oldPosition;
		const sf::Vector2f movement = direction * movementSpeed * deltaTime;

		// Resolve axes separately so the Player can slide along walls.
		sf::Vector2f candidate = newPosition;
		candidate.x += movement.x;
		if (canOccupy(candidate))
			newPosition.x = candidate.x;

		candidate = newPosition;
		candidate.y += movement.y;
		if (canOccupy(candidate))
			newPosition.y = candidate.y;
		player.setPosition(newPosition);
		const bool playerAttackWasActive = playerAttackState.animationActive;
		const ai::PlayerAttackUpdate playerAttackUpdate =
			ai::updatePlayerAttack(playerAttackState, deltaTime);

		// Use the player's collision-foot bottom and the Skeleton's visible foot line.
		sf::Vector2f playerGroundPosition{
			player.getPosition().x,
			player.getPosition().y + playerColliderTopOffset + playerColliderHeight
		};
		const bool playerVelocityReliable = ai::updateSummonedPlayerVelocity(
			summonedPlayerVelocityState, playerGroundPosition, deltaTime);
		constexpr float skeletonFootYInFrame = 244.f;
		if (playerAttackUpdate.damageFrame)
		{
			for (std::size_t i = 0; i < enemies.size(); ++i)
			{
				if (enemyHealth[i].isDefeated())
					continue;
				const sf::Vector2f enemyGround = enemies[i].sprite.getTransform().transformPoint(
					{ playerFrameSize / 2.f, skeletonFootYInFrame });
				const bool clearLineOfSight = ai::hasClearLineOfSight(
					playerGroundPosition, enemyGround, ogreRayCanOccupy, 8.f);
				const int healthBefore = enemyHealth[i].current;
				if (ai::applyPlayerAttackDamage(playerAttackUpdate, enemyHealth[i],
					playerGroundPosition, playerColliderWidth, playerColliderHeight,
					enemyGround, enemyFootWidths[i], enemyFootHeights[i], clearLineOfSight))
				{
					const int damage = healthBefore - enemyHealth[i].current;
					evaluationLogger.recordCombat(evaluationTimeSeconds, "Player",
						"player_attack_hit", ai::distanceBetween(playerGroundPosition, enemyGround),
						clearLineOfSight, "player", std::string(enemySpawns[i].role),
						std::string(enemyInstanceIds[i]), playerAttackId);
					evaluationLogger.recordCombat(evaluationTimeSeconds, "Player",
						"damage_applied", ai::distanceBetween(playerGroundPosition, enemyGround),
						clearLineOfSight, "player", std::string(enemySpawns[i].role),
						std::string(enemyInstanceIds[i]), playerAttackId, damage);
					std::cout << "Player hit " << enemySpawns[i].role << " for "
						<< ai::playerAttackDamage << " damage ("
						<< enemyHealth[i].current << " HP remaining).\n";
				}
			}
			for (std::size_t i = 0; i < summonedGoblinSprites.size(); ++i)
			{
				if (summonedGoblinHealth[i].isDefeated())
					continue;
				const bool clearLineOfSight = ai::hasClearLineOfSight(
					playerGroundPosition, summonedGoblinGround[i], ogreRayCanOccupy, 8.f);
				const int healthBefore = summonedGoblinHealth[i].current;
				if (ai::applyPlayerAttackDamage(playerAttackUpdate, summonedGoblinHealth[i],
					playerGroundPosition, playerColliderWidth, playerColliderHeight,
					summonedGoblinGround[i], summonedGoblinColliderWidth,
					summonedGoblinColliderHeight, clearLineOfSight))
				{
					const int damage = healthBefore - summonedGoblinHealth[i].current;
					evaluationLogger.recordCombat(evaluationTimeSeconds, "Player",
						"player_attack_hit",
						ai::distanceBetween(playerGroundPosition, summonedGoblinGround[i]),
						clearLineOfSight, "player", std::string(summonedGoblinRoles[i]),
						std::string(summonedGoblinInstanceIds[i]), playerAttackId);
					evaluationLogger.recordCombat(evaluationTimeSeconds, "Player",
						"damage_applied",
						ai::distanceBetween(playerGroundPosition, summonedGoblinGround[i]),
						clearLineOfSight, "player", std::string(summonedGoblinRoles[i]),
						std::string(summonedGoblinInstanceIds[i]), playerAttackId, damage);
					std::cout << "Player hit " << summonedGoblinRoles[i] << " for "
						<< ai::playerAttackDamage << " damage ("
						<< summonedGoblinHealth[i].current << " HP remaining).\n";
					if (i == 2 && !summonedGoblinHealth[i].isDefeated())
						ai::beginSummonedCasterHurt(summonedCasterHurtState,
							summonedGoblinGround[i], playerGroundPosition);
				}
			}
		}
		if (playerAttackWasActive && !playerAttackUpdate.animationActive)
		{
			evaluationLogger.finishPlayerAttack(evaluationTimeSeconds, playerAttackId);
			playerAttackId = 0;
		}
		skeletonContext.enemyPosition = enemies[0].sprite.getTransform().transformPoint(
			{ playerFrameSize / 2.f, skeletonFootYInFrame });
		skeletonContext.playerPosition = playerGroundPosition;
		skeletonContext.attackCycleActive = skeletonAttack.animationActive;
		ai::updateSkeletonVisibility(skeletonContext);
		skeletonContext.hasLineOfSight = ai::hasClearLineOfSight(
			skeletonContext.enemyPosition, skeletonContext.playerPosition, skeletonCanOccupy, 12.f);
		const ai::EnemyContext::Action previousSkeletonAction = skeletonContext.currentAction;
		if (playerHealth.current > 0 && !enemyHealth[0].isDefeated())
		{
			const auto tickStart = std::chrono::steady_clock::now();
			skeletonTree.tick(skeletonContext, deltaTime);
			const auto tickDuration = std::chrono::duration_cast<std::chrono::microseconds>(
				std::chrono::steady_clock::now() - tickStart).count();
			evaluationLogger.recordBehaviourTreeTick(evaluationTimeSeconds,
				"Skeleton Guard", static_cast<std::uint64_t>(tickDuration));
		}
		else
		{
			skeletonContext.currentAction = ai::EnemyContext::Action::Idle;
			skeletonContext.moveDirection = { 0.f, 0.f };
			skeletonContext.playerVisible = false;
		}
		if (skeletonContext.currentAction != previousSkeletonAction)
		{
			const char* actionName = "Idle";
			if (skeletonContext.currentAction == ai::EnemyContext::Action::Attack)
				actionName = "Attack";
			else if (skeletonContext.currentAction == ai::EnemyContext::Action::Chase)
				actionName = "Chase";
			else if (skeletonContext.currentAction == ai::EnemyContext::Action::Patrol)
				actionName = "Patrol";
			std::cout << "Skeleton Guard: " << actionName << '\n';
		}
		if (playerHealth.current > 0 && !enemyHealth[0].isDefeated())
			evaluationLogger.recordAction(evaluationTimeSeconds, "Skeleton Guard",
				skeletonContext.currentAction == ai::EnemyContext::Action::Attack ? "Attack" :
				skeletonContext.currentAction == ai::EnemyContext::Action::Chase ? "Chase" :
				skeletonContext.currentAction == ai::EnemyContext::Action::Patrol ? "Patrol" : "Idle",
				ai::distanceBetween(skeletonContext.enemyPosition, skeletonContext.playerPosition),
				skeletonContext.hasLineOfSight);
		evaluationLogger.recordDetection(evaluationTimeSeconds, "Skeleton Guard",
			skeletonContext.playerVisible,
			ai::distanceBetween(skeletonContext.enemyPosition, skeletonContext.playerPosition),
			skeletonContext.hasLineOfSight);

		const bool pathWasUnavailable = skeletonPathState.pathFailed;
		sf::Vector2f skeletonMovement = ai::followSkeletonPath(
			skeletonContext, skeletonPathState, deltaTime, dungeon,
			static_cast<float>(tileSize), skeletonCellWalkable, skeletonCanOccupy,
			skeletonNavigationGroundOffset,
			[&](bool success, std::uint64_t durationMicroseconds)
			{
				evaluationLogger.recordAStar(evaluationTimeSeconds, "Skeleton Guard",
					success, durationMicroseconds);
			});
		if (skeletonContext.currentAction == ai::EnemyContext::Action::Patrol)
			skeletonMovement = ai::followPatrolRoute(skeletonContext, skeletonPatrolState,
				deltaTime, dungeon, static_cast<float>(tileSize), skeletonCellWalkable,
				skeletonCanOccupy, skeletonNavigationGroundOffset,
				[&](bool success, std::uint64_t durationMicroseconds)
				{
					evaluationLogger.recordAStar(evaluationTimeSeconds, "Skeleton Guard",
						success, durationMicroseconds);
				});
		if (!pathWasUnavailable && skeletonPathState.pathFailed &&
			skeletonContext.currentAction == ai::EnemyContext::Action::Chase)
			std::cerr << "Skeleton Guard: no A* path to Player; holding position.\n";
		const bool skeletonIsWalking = skeletonMovement.x != 0.f || skeletonMovement.y != 0.f;
		skeletonContext.hasLineOfSight = ai::hasClearLineOfSight(
			skeletonContext.enemyPosition, skeletonContext.playerPosition, skeletonCanOccupy, 12.f);
		const float distanceToPlayer = ai::distanceBetween(
			skeletonContext.enemyPosition, skeletonContext.playerPosition);
		const bool skeletonAttackWasActive = skeletonAttack.animationActive;
		const bool skeletonHitWasApplied = skeletonAttack.hitApplied;
		const int playerHealthBeforeSkeleton = playerHealth.current;
		const ai::SkeletonAttackUpdate attackUpdate = ai::updateSkeletonAttack(
			skeletonAttack, playerHealth,
			skeletonContext.currentAction == ai::EnemyContext::Action::Attack,
			distanceToPlayer, skeletonContext.attackRange,
			skeletonContext.hasLineOfSight, deltaTime);
		skeletonContext.attackCycleActive = attackUpdate.animationActive;
		if (attackUpdate.damageApplied)
		{
			evaluationLogger.recordCombat(evaluationTimeSeconds, "Skeleton Guard", "attack_hit",
				distanceToPlayer, skeletonContext.hasLineOfSight,
				std::string(enemyInstanceIds[0]), "Player", "player", skeletonAttackId);
			evaluationLogger.recordCombat(evaluationTimeSeconds, "Skeleton Guard", "damage_applied",
				distanceToPlayer, skeletonContext.hasLineOfSight,
				std::string(enemyInstanceIds[0]), "Player", "player", skeletonAttackId,
				playerHealthBeforeSkeleton - playerHealth.current);
			std::cout << "Player hit by Skeleton Guard: " << playerHealth.current << " HP remaining.\n";
			skeletonAttackId = 0;
		}
		if (!skeletonAttackWasActive && attackUpdate.animationActive)
			skeletonAttackId = evaluationLogger.recordCombat(evaluationTimeSeconds,
				"Skeleton Guard", "attack_attempt", distanceToPlayer,
				skeletonContext.hasLineOfSight, std::string(enemyInstanceIds[0]), "Player", "player");
		if (!skeletonHitWasApplied && skeletonAttack.hitApplied && !attackUpdate.damageApplied)
		{
			evaluationLogger.recordCombat(evaluationTimeSeconds, "Skeleton Guard", "attack_miss",
				distanceToPlayer, skeletonContext.hasLineOfSight,
				std::string(enemyInstanceIds[0]), "Player", "player", skeletonAttackId);
			skeletonAttackId = 0;
		}
		if (skeletonAttackWasActive && !attackUpdate.animationActive &&
			!skeletonHitWasApplied && !skeletonAttack.hitApplied)
		{
			evaluationLogger.recordCombat(evaluationTimeSeconds, "Skeleton Guard", "attack_miss",
				distanceToPlayer, skeletonContext.hasLineOfSight,
				std::string(enemyInstanceIds[0]), "Player", "player", skeletonAttackId);
			skeletonAttackId = 0;
		}
		if (playerHealth.current == 0 && !defeatReported)
		{
			std::cout << "Player defeated.\n";
			defeatReported = true;
		}

		// Use each sprite's ground point and the Player's ground point in world space.
		constexpr float archerFootYInFrame = 244.f;
		archerContext.enemyPosition = enemies[1].sprite.getTransform().transformPoint(
			{ playerFrameSize / 2.f, archerFootYInFrame });
		archerContext.playerPosition = playerGroundPosition;
		archerContext.hasLineOfSight = ai::hasClearLineOfSight(
			archerContext.enemyPosition, archerContext.playerPosition, archerRayCanOccupy, 12.f);
		ai::updateArcherVisibility(archerContext);
		if (playerHealth.current > 0 && !enemyHealth[1].isDefeated() &&
			ai::activateArcherDesperation(archerDesperationState, enemyHealth[1].current))
		{
			evaluationLogger.recordCombat(evaluationTimeSeconds, "Goblin Archer",
				"archer_desperation_activated", ai::archerDistance(archerContext),
				archerContext.hasLineOfSight, std::string(enemyInstanceIds[1]));
			const auto destination = ai::findArcherShootingCell(
				archerContext.enemyPosition, archerContext.playerPosition, dungeon,
				static_cast<float>(tileSize), archerCellWalkable,
				[&](const sf::Vector2f& from, const sf::Vector2f& to)
				{
					return ai::hasClearLineOfSight(from, to, archerRayCanOccupy, 12.f);
				},
				[&](bool success, std::uint64_t durationMicroseconds)
				{
					evaluationLogger.recordAStar(evaluationTimeSeconds, "Goblin Archer",
						success, durationMicroseconds);
				});
			archerDesperationState.teleported = true;
			if (destination)
			{
				const sf::Vector2f previousPosition = archerContext.enemyPosition;
				archerContext.enemyPosition = ai::gridCellWaypoint(*destination,
					static_cast<float>(tileSize), ai::archerNavigationGroundOffset);
				if (archerContext.enemyPosition != previousPosition)
					evaluationLogger.recordCombat(evaluationTimeSeconds, "Goblin Archer",
						"archer_teleport", ai::archerDistance(archerContext),
						archerContext.hasLineOfSight, std::string(enemyInstanceIds[1]));
				archerPathState = {};
				std::cout << "Goblin Archer entered desperation mode and repositioned.\n";
			}
			else
			{
				evaluationLogger.recordCombat(evaluationTimeSeconds, "Goblin Archer",
					"archer_teleport_no_destination", ai::archerDistance(archerContext),
					archerContext.hasLineOfSight, std::string(enemyInstanceIds[1]));
				std::cout << "Goblin Archer entered desperation mode; no clear shooting destination was available.\n";
			}
			archerContext.hasLineOfSight = ai::hasClearLineOfSight(
				archerContext.enemyPosition, archerContext.playerPosition, archerRayCanOccupy, 12.f);
			ai::updateArcherVisibility(archerContext);
		}
		const ai::EnemyContext::Action previousArcherAction = archerContext.currentAction;
		if (playerHealth.current > 0 && !enemyHealth[1].isDefeated())
		{
			const auto tickStart = std::chrono::steady_clock::now();
			archerTree.tick(archerContext, deltaTime);
			const auto tickDuration = std::chrono::duration_cast<std::chrono::microseconds>(
				std::chrono::steady_clock::now() - tickStart).count();
			evaluationLogger.recordBehaviourTreeTick(evaluationTimeSeconds,
				"Goblin Archer", static_cast<std::uint64_t>(tickDuration));
		}
		else
		{
			archerContext.currentAction = ai::EnemyContext::Action::Idle;
			archerContext.moveDirection = { 0.f, 0.f };
			archerContext.playerVisible = false;
		}
		if (archerContext.currentAction != previousArcherAction)
		{
			const char* actionName = "Idle";
			switch (archerContext.currentAction)
			{
			case ai::EnemyContext::Action::Retreat:      actionName = "Retreat"; break;
			case ai::EnemyContext::Action::RangedAttack: actionName = "Ranged Attack"; break;
			case ai::EnemyContext::Action::Approach:     actionName = "Approach"; break;
			case ai::EnemyContext::Action::Reposition:   actionName = "Reposition"; break;
			case ai::EnemyContext::Action::Patrol:       actionName = "Patrol"; break;
			default: break;
			}
			std::cout << "Goblin Archer: " << actionName << '\n';
		}
		const char* archerActionName = "Idle";
		switch (archerContext.currentAction)
		{
		case ai::EnemyContext::Action::Retreat:      archerActionName = "Retreat"; break;
		case ai::EnemyContext::Action::RangedAttack: archerActionName = "RangedAttack"; break;
		case ai::EnemyContext::Action::Approach:     archerActionName = "Approach"; break;
		case ai::EnemyContext::Action::Reposition:   archerActionName = "Reposition"; break;
		case ai::EnemyContext::Action::Patrol:       archerActionName = "Patrol"; break;
		default: break;
		}
		if (playerHealth.current > 0 && !enemyHealth[1].isDefeated())
			evaluationLogger.recordAction(evaluationTimeSeconds, "Goblin Archer",
				archerActionName,
				ai::archerDistance(archerContext), archerContext.hasLineOfSight);
		evaluationLogger.recordDetection(evaluationTimeSeconds, "Goblin Archer",
			archerContext.playerVisible, ai::archerDistance(archerContext),
			archerContext.hasLineOfSight);
		const bool archerPathWasUnavailable = archerPathState.pathFailed;
		sf::Vector2f archerMovement = ai::moveArcher(
			archerContext, archerPathState, deltaTime, dungeon,
			static_cast<float>(tileSize), archerCellWalkable, archerCanOccupy,
			[&](const sf::Vector2f& from, const sf::Vector2f& to)
			{
				return ai::hasClearLineOfSight(from, to, archerRayCanOccupy, 12.f);
			},
			[&](bool success, std::uint64_t durationMicroseconds)
			{
				evaluationLogger.recordAStar(evaluationTimeSeconds, "Goblin Archer",
					success, durationMicroseconds);
			});
		if (archerContext.currentAction == ai::EnemyContext::Action::Patrol)
			archerMovement = ai::followPatrolRoute(archerContext, archerPatrolState,
				deltaTime, dungeon, static_cast<float>(tileSize), archerCellWalkable,
				archerCanOccupy, ai::archerNavigationGroundOffset,
				[&](bool success, std::uint64_t durationMicroseconds)
				{
					evaluationLogger.recordAStar(evaluationTimeSeconds, "Goblin Archer",
						success, durationMicroseconds);
				});
		if (!archerPathWasUnavailable && archerPathState.pathFailed &&
			(archerContext.currentAction == ai::EnemyContext::Action::Retreat ||
			 archerContext.currentAction == ai::EnemyContext::Action::Approach ||
			 archerContext.currentAction == ai::EnemyContext::Action::Reposition))
			std::cerr << "Goblin Archer: no valid route or firing position; holding position.\n";
		const bool archerIsWalking = archerMovement.x != 0.f || archerMovement.y != 0.f;
		if (archerIsWalking)
		{
			if (std::abs(archerMovement.x) > std::abs(archerMovement.y))
				archerFacingRow = archerMovement.x > 0.f ? 3 : 2;
			else
				archerFacingRow = archerMovement.y > 0.f ? 0 : 1;
		}
		constexpr float archerScale = 0.8f;
		constexpr float archerFootOffset =
			(244.f - playerFrameSize / 2.f) * archerScale;
		enemies[1].sprite.setPosition({ archerContext.enemyPosition.x,
			archerContext.enemyPosition.y - archerFootOffset });

		if (archerContext.currentAction == ai::EnemyContext::Action::RangedAttack)
		{
			const sf::Vector2f toPlayer = archerContext.playerPosition - archerContext.enemyPosition;
			if (std::abs(toPlayer.x) > std::abs(toPlayer.y))
				archerFacingRow = toPlayer.x > 0.f ? 3 : 2;
			else
				archerFacingRow = toPlayer.y > 0.f ? 0 : 1;
		}

		if (enemyHealth[1].isDefeated())
			archerProjectiles.clear();
		const int archerHits = enemyHealth[1].isDefeated() ? 0 :
			ai::updateArcherProjectiles(archerProjectiles,
				deltaTime, playerGroundPosition, playerColliderWidth, playerColliderHeight,
				playerHealth, arrowCanOccupy);
		if (archerHits > 0)
		{
			std::cout << "Player hit by Goblin Archer: " << playerHealth.current
				<< " HP remaining.\n";
		}
		for (ai::ArcherProjectile& projectile : archerProjectiles)
		{
			if (!projectile.active && !projectile.outcomeReported)
			{
				if (projectile.hitPlayer)
				{
					evaluationLogger.recordCombat(evaluationTimeSeconds, "Goblin Archer",
						"attack_hit", ai::archerDistance(archerContext),
						archerContext.hasLineOfSight, std::string(enemyInstanceIds[1]),
						"Player", "player", projectile.attackId);
					evaluationLogger.recordCombat(evaluationTimeSeconds, "Goblin Archer",
						"damage_applied", ai::archerDistance(archerContext),
						archerContext.hasLineOfSight, std::string(enemyInstanceIds[1]),
						"Player", "player", projectile.attackId, projectile.damageApplied);
				}
				else
					evaluationLogger.recordCombat(evaluationTimeSeconds, "Goblin Archer",
						"attack_miss", ai::archerDistance(archerContext),
						archerContext.hasLineOfSight, std::string(enemyInstanceIds[1]),
						"Player", "player", projectile.attackId);
				projectile.outcomeReported = true;
			}
		}
		archerProjectiles.erase(std::remove_if(archerProjectiles.begin(), archerProjectiles.end(),
			[](const ai::ArcherProjectile& projectile) { return !projectile.active; }),
			archerProjectiles.end());

		const ai::ArcherAttackUpdate archerAttackUpdate = ai::updateArcherAttack(
			archerAttackState,
			!enemyHealth[1].isDefeated() &&
			archerContext.currentAction == ai::EnemyContext::Action::RangedAttack,
			deltaTime, archerDesperationState.active
				? ai::archerDesperationAttackRateMultiplier : 1.f);
		if (archerAttackUpdate.releaseProjectile)
		{
			const sf::Vector2f toPlayer = archerContext.playerPosition - archerContext.enemyPosition;
			const float distance = std::sqrt(toPlayer.x * toPlayer.x + toPlayer.y * toPlayer.y);
			if (distance > 0.001f)
			{
				const sf::Vector2f aim = toPlayer / distance;
				const sf::Vector2f bowOrigin = archerContext.enemyPosition +
					sf::Vector2f{ 0.f, -48.f } + aim * 28.f;
				ai::ArcherProjectile projectile = ai::makeArcherProjectile(
					bowOrigin, archerContext.playerPosition);
				if (projectile.active)
				{
					projectile.attackId = evaluationLogger.recordCombat(evaluationTimeSeconds,
						"Goblin Archer", "attack_attempt", distance,
						archerContext.hasLineOfSight, std::string(enemyInstanceIds[1]),
						"Player", "player");
					archerProjectiles.push_back(projectile);
				}
			}
		}
		if (playerHealth.current == 0 && !defeatReported)
		{
			std::cout << "Player defeated.\n";
			defeatReported = true;
		}

		// The stationary Ogre makes decisions using ground positions in world space.
		if (!enemyHealth[2].isDefeated() &&
			ai::activateOgrePhaseTwo(ogrePhaseState, ogreContext, enemyHealth[2].current))
		{
			evaluationLogger.recordCombat(evaluationTimeSeconds, "Dungeon Ogre",
				"ogre_phase2_activated", ai::ogreDistance(ogreContext),
				ogreContext.hasLineOfSight, std::string(enemyInstanceIds[2]));
			std::cout << "Dungeon Ogre entered Phase 2; Summon is queued.\n";
		}
		ogreContext.playerPosition = playerGroundPosition;
		ogreContext.hasLineOfSight = ai::hasClearLineOfSight(
			ogreContext.enemyPosition, ogreContext.playerPosition, ogreRayCanOccupy, 12.f);
		ai::updateOgreVisibility(ogreContext, ogrePhaseState.phaseTwoActive);
		ogreContext.patrolAllowed = !ogrePhaseState.phaseTwoActive;
		ogreContext.summonAvailable = ogrePhaseState.phaseTwoActive &&
			!ogreSummonState.completed && !enemyHealth[2].isDefeated();
		const auto findSafeSummonPositions = [&]
		{
			return ai::findOgreSummonPositions(ogreContext.enemyPosition,
				tilesAcross, tilesDown, static_cast<float>(tileSize),
				summonedGoblinCellWalkable,
				[&](const sf::Vector2f& position)
				{
					if (!summonedGoblinCanOccupy(position) ||
						footprintsOverlap(position, summonedGoblinColliderWidth,
							summonedGoblinColliderHeight, playerGroundPosition,
							playerColliderWidth, playerColliderHeight))
						return false;
					const std::array<sf::Vector2f, 3> enemyPositions{
						skeletonContext.enemyPosition, archerContext.enemyPosition,
						ogreContext.enemyPosition };
					for (std::size_t enemy = 0; enemy < enemyPositions.size(); ++enemy)
					{
						if (!enemyHealth[enemy].isDefeated() &&
							footprintsOverlap(position, summonedGoblinColliderWidth,
								summonedGoblinColliderHeight, enemyPositions[enemy],
								enemyFootWidths[enemy], enemyFootHeights[enemy]))
							return false;
					}
					return true;
				});
		};
		const auto setCircleLayout = [&](const std::array<sf::Vector2f, 3>& goblinPositions)
		{
			const ai::OgreSummonCircleLayout layout = ai::makeOgreSummonCircleLayout(
				ogreContext.enemyPosition, goblinPositions);
			summoningCircle.setPosition(layout.center);
			const float scale = layout.size.x / (ai::ogreSummonCircleRadius * 2.f);
			summoningCircle.setScale({ scale, scale });
		};
		const ai::EnemyContext::Action previousOgreAction = ogreContext.currentAction;
		ai::OgreCombatUpdate ogreAttackUpdate{};
		bool ogreSummonStartedThisFrame = false;
		if (playerHealth.current > 0 && !enemyHealth[2].isDefeated())
		{
			const auto tickStart = std::chrono::steady_clock::now();
			ogreTree.tick(ogreContext, deltaTime);
			const auto tickDuration = std::chrono::duration_cast<std::chrono::microseconds>(
				std::chrono::steady_clock::now() - tickStart).count();
			evaluationLogger.recordBehaviourTreeTick(evaluationTimeSeconds,
				"Dungeon Ogre", static_cast<std::uint64_t>(tickDuration));
			if (ogreContext.currentAction == ai::EnemyContext::Action::Summon &&
				previousOgreAction != ai::EnemyContext::Action::Summon &&
				ai::beginOgreSummon(ogreSummonState))
			{
				ogreSummonStartedThisFrame = true;
				evaluationLogger.recordCombat(evaluationTimeSeconds, "Dungeon Ogre",
					"summon_activated", ai::ogreDistance(ogreContext),
					ogreContext.hasLineOfSight, std::string(enemyInstanceIds[2]));
				const sf::Vector2f knockback = ai::applyOgreSummonKnockback(
					player.getPosition(), playerGroundPosition, ogreContext.enemyPosition,
					canOccupy);
				if (knockback.x != 0.f || knockback.y != 0.f)
				{
					player.move(knockback);
					playerGroundPosition += knockback;
					evaluationLogger.recordCombat(evaluationTimeSeconds, "Dungeon Ogre",
						"player_knockback", ai::ogreDistance(ogreContext),
						ogreContext.hasLineOfSight, std::string(enemyInstanceIds[2]), "Player", "player");
				}
				const ai::OgreSummonPositionSearch initialSearch = findSafeSummonPositions();
				const std::array<sf::Vector2f, 3> initialPositions =
					initialSearch.positions.value_or(std::array<sf::Vector2f, 3>{
						ogreContext.enemyPosition, ogreContext.enemyPosition,
						ogreContext.enemyPosition });
				setCircleLayout(initialPositions);
			}
			const bool ogreHitWasApplied = ogreCombatState.hitApplied;
			const int playerHealthBeforeOgre = playerHealth.current;
			ogreAttackUpdate = ai::updateOgreCombat(
				ogreCombatState, ogreContext, playerHealth, deltaTime);
			if (ogreAttackUpdate.attackStarted)
				ogreAttackId = evaluationLogger.recordCombat(evaluationTimeSeconds,
					"Dungeon Ogre", "attack_attempt", ai::ogreDistance(ogreContext),
					ogreContext.hasLineOfSight, std::string(enemyInstanceIds[2]),
					"Player", "player");
			if (!ogreHitWasApplied && ogreCombatState.hitApplied)
			{
				if (ogreAttackUpdate.damageApplied)
				{
					evaluationLogger.recordCombat(evaluationTimeSeconds, "Dungeon Ogre",
						"attack_hit", ai::ogreDistance(ogreContext),
						ogreContext.hasLineOfSight, std::string(enemyInstanceIds[2]),
						"Player", "player", ogreAttackId);
					evaluationLogger.recordCombat(evaluationTimeSeconds, "Dungeon Ogre",
						"damage_applied", ai::ogreDistance(ogreContext),
						ogreContext.hasLineOfSight, std::string(enemyInstanceIds[2]),
						"Player", "player", ogreAttackId,
						playerHealthBeforeOgre - playerHealth.current);
				}
				else
					evaluationLogger.recordCombat(evaluationTimeSeconds, "Dungeon Ogre",
						"attack_miss", ai::ogreDistance(ogreContext),
						ogreContext.hasLineOfSight, std::string(enemyInstanceIds[2]),
						"Player", "player", ogreAttackId);
				ogreAttackId = 0;
			}
		}
		else
		{
			ogreContext.currentAction = ai::EnemyContext::Action::Idle;
			ogreContext.moveDirection = { 0.f, 0.f };
			ogreContext.playerVisible = false;
			ogreContext.attackCycleActive = false;
			ogreContext.summonAvailable = false;
			ogreCombatState = {};
			ogreSummonState.sequenceActive = false;
			ogreSummonState.completed = true;
		}
		bool ogreSummonSpawnedThisFrame = false;
		if (!ogreSummonStartedThisFrame &&
			ogreContext.currentAction == ai::EnemyContext::Action::Summon &&
			ai::updateOgreSummon(ogreSummonState, deltaTime))
		{
			const ai::OgreSummonPositionSearch spawnSearch = findSafeSummonPositions();
			if (spawnSearch.positions)
			{
				std::vector<sf::Sprite> newGoblinSprites;
				newGoblinSprites.reserve(spawnSearch.positions->size());
				for (std::size_t goblinIndex = 0;
					goblinIndex < spawnSearch.positions->size(); ++goblinIndex)
				{
					const sf::Vector2f ground = (*spawnSearch.positions)[goblinIndex];
					const bool caster = goblinIndex == 2;
					const int frameSize = caster
						? static_cast<int>(std::lround(summonedCasterFrameSize)) : playerFrameSize;
					const float scale = caster ? 0.5f : summonedGoblinScale;
					const sf::Texture& idleTexture = caster
						? goblinCasterIdleTexture : summonedGoblinTexture;
					const sf::IntRect frameRect = caster ? summonedCasterFrameRect(0, 0)
						: sf::IntRect({ 0, 0 }, { frameSize, frameSize });
					sf::Sprite sprite(idleTexture, frameRect);
					sprite.setOrigin({ frameRect.size.x / 2.f, frameRect.size.y / 2.f });
					sprite.setScale({ scale, scale });
					const float feetInFrame = caster ? 300.f : 244.f;
					sprite.setPosition({ ground.x,
						ground.y - (feetInFrame - frameSize / 2.f) * scale });
					newGoblinSprites.push_back(std::move(sprite));
				}
				summonedGoblinSprites.swap(newGoblinSprites);
				summonedGoblinGround = *spawnSearch.positions;
				for (std::size_t i = 0; i < summonedGoblinContexts.size(); ++i)
				{
					auto& context = summonedGoblinContexts[i];
					context.detectionRange = i == 2 ? ai::summonedCasterDetectionRange
						: ai::summonedGoblinDetectionRange;
					context.moveSpeed = i == 2 ? ai::summonedCasterSpeed
						: ai::summonedMeleeGoblinSpeed;
					context.attackRange = i == 2 ? 0.f : ai::summonedMeleeGoblinRange;
					context.enemyPosition = summonedGoblinGround[i];
					context.playerPosition = playerGroundPosition;
					context.currentAction = ai::EnemyContext::Action::Idle;
				}
				setCircleLayout(summonedGoblinGround);
				summonedGoblinHealth = {
					ai::EnemyHealth{ ai::summonedGoblinHealth },
					ai::EnemyHealth{ ai::summonedGoblinHealth },
					ai::EnemyHealth{ ai::summonedGoblinHealth }
				};
				ai::completeOgreSummon(ogreSummonState);
				ogreSummonSpawnedThisFrame = true;
				ogreContext.summonAvailable = false;
				evaluationLogger.recordCombat(evaluationTimeSeconds, "Dungeon Ogre",
					"goblins_spawned", ai::ogreDistance(ogreContext),
					ogreContext.hasLineOfSight, std::string(enemyInstanceIds[2]));
				evaluationLogger.recordCombat(evaluationTimeSeconds, "Dungeon Ogre",
					"summon_completed", ai::ogreDistance(ogreContext),
					ogreContext.hasLineOfSight, std::string(enemyInstanceIds[2]));
			}
			else
			{
				std::cerr << "Dungeon Ogre summon retry: found "
					<< spawnSearch.safeNearbyCells << " safe positions among "
					<< spawnSearch.nearbyWalkableCells
					<< " nearby walkable tiles; exactly three are required. Retrying in "
					<< ai::ogreSummonRetrySeconds << " seconds.\n";
				ai::failOgreSummonSpawn(ogreSummonState);
			}
		}
		if (!ogreSummonSpawnedThisFrame)
			ai::updateOgreSummonCircle(ogreSummonState, deltaTime);
		if (ogreAttackUpdate.attackStarted)
			ogreAnimationState.facingRow = ai::ogreFacingRow(ogreContext.enemyPosition,
				ogreContext.playerPosition);
		if (ogreAttackUpdate.damageApplied)
			std::cout << "Dungeon Ogre hit the Player for " << ai::ogreHeavyAttackDamage << " damage.\n";
		if (ogreContext.currentAction != previousOgreAction)
		{
			const char* actionName = "Idle";
			switch (ogreContext.currentAction)
			{
			case ai::EnemyContext::Action::Chase:       actionName = "Chase"; break;
			case ai::EnemyContext::Action::HeavyAttack: actionName = "HeavyAttack"; break;
			case ai::EnemyContext::Action::Recovery:    actionName = "Recovery"; break;
			case ai::EnemyContext::Action::Summon:      actionName = "Summon"; break;
			case ai::EnemyContext::Action::Patrol:      actionName = "Patrol"; break;
			default: break;
			}
			std::cout << "Dungeon Ogre: " << actionName << '\n';
		}
		const char* ogreActionName = "Idle";
		switch (ogreContext.currentAction)
		{
		case ai::EnemyContext::Action::Chase:       ogreActionName = "Chase"; break;
		case ai::EnemyContext::Action::HeavyAttack: ogreActionName = "HeavyAttack"; break;
		case ai::EnemyContext::Action::Recovery:    ogreActionName = "Recovery"; break;
		case ai::EnemyContext::Action::Summon:      ogreActionName = "Summon"; break;
		case ai::EnemyContext::Action::Patrol:      ogreActionName = "Patrol"; break;
		default: break;
		}
		if (playerHealth.current > 0 && !enemyHealth[2].isDefeated())
			evaluationLogger.recordAction(evaluationTimeSeconds, "Dungeon Ogre",
				ogreActionName, ai::ogreDistance(ogreContext), ogreContext.hasLineOfSight);
		evaluationLogger.recordDetection(evaluationTimeSeconds, "Dungeon Ogre",
			ogreContext.playerVisible, ai::ogreDistance(ogreContext),
			ogreContext.hasLineOfSight);
		if (ogreContext.currentAction == ai::EnemyContext::Action::Recovery &&
			previousOgreAction != ai::EnemyContext::Action::Recovery)
			evaluationLogger.recordCombat(evaluationTimeSeconds, "Dungeon Ogre",
				"recovery_started", ai::ogreDistance(ogreContext), ogreContext.hasLineOfSight,
				std::string(enemyInstanceIds[2]));
		const bool ogrePathWasUnavailable = ogrePathState.pathFailed;
		sf::Vector2f ogreMovement = ai::followOgrePath(
			ogreContext, ogrePathState, deltaTime, dungeon,
			static_cast<float>(tileSize), ogreCellWalkable, ogreCanOccupy,
			ai::ogreNavigationGroundOffset,
			[&](bool success, std::uint64_t durationMicroseconds)
			{
				evaluationLogger.recordAStar(evaluationTimeSeconds, "Dungeon Ogre",
					success, durationMicroseconds);
			});
		if (ogreContext.currentAction == ai::EnemyContext::Action::Patrol)
			ogreMovement = ai::followPatrolRoute(ogreContext, ogrePatrolState,
				deltaTime, dungeon, static_cast<float>(tileSize), ogreCellWalkable,
				ogreCanOccupy, ai::ogreNavigationGroundOffset,
				[&](bool success, std::uint64_t durationMicroseconds)
				{
					evaluationLogger.recordAStar(evaluationTimeSeconds, "Dungeon Ogre",
						success, durationMicroseconds);
				});
		if (!ogrePathWasUnavailable && ogrePathState.pathFailed &&
			ogreContext.currentAction == ai::EnemyContext::Action::Chase)
			std::cerr << "Dungeon Ogre: no A* path to Player; holding position.\n";
		const ai::OgreLocomotionFrame ogreLocomotion = ai::updateOgreLocomotion(
			ogreAnimationState, ogreMovement.x, ogreMovement.y, deltaTime,
			ogreAttackUpdate.animationActive, idleFramesPerSecond, walkFramesPerSecond);
		const bool ogreIsWalking = ogreLocomotion.walking;
		constexpr float ogreScale = 1.05f;
		if (ogreAttackUpdate.animationActive)
		{
			enemies[2].sprite.setTexture(ogreAttackTexture);
			enemies[2].sprite.setTextureRect(sf::IntRect(
				{ ogreAttackUpdate.frame * playerFrameSize,
					ogreLocomotion.facingRow * playerFrameSize },
				{ playerFrameSize, playerFrameSize }));
		}
		else
		{
			enemies[2].sprite.setTexture(ogreIsWalking ? ogreWalkTexture : enemies[2].texture);
			enemies[2].sprite.setTextureRect(sf::IntRect(
				{ ogreLocomotion.frame * playerFrameSize,
					ogreLocomotion.facingRow * playerFrameSize },
				{ playerFrameSize, playerFrameSize }));
		}
		const int ogreRenderedFrame = ogreAttackUpdate.animationActive
			? ogreAttackUpdate.frame : ogreLocomotion.frame;
		enemies[2].sprite.setPosition(ai::ogreSpritePositionForGround(
			ogreContext.enemyPosition, ogreScale, ogreAttackUpdate.animationActive,
			ogreIsWalking, ogreRenderedFrame));

		// Each summoned Goblin owns its own context, tree, path and combat timers.
		for (std::size_t i = 0; i < summonedGoblinSprites.size(); ++i)
		{
			auto& context = summonedGoblinContexts[i];
			const bool caster = i == 2;
			const std::string role(summonedGoblinRoles[i]);
			if (summonedGoblinHealth[i].isDefeated() || playerHealth.current <= 0)
			{
				context.currentAction = ai::EnemyContext::Action::Idle;
				context.moveDirection = {};
				if (caster)
					summonedFireballs.clear();
				continue;
			}
			context.enemyPosition = summonedGoblinGround[i];
			context.playerPosition = playerGroundPosition;
			context.hasLineOfSight = ai::hasClearLineOfSight(
				context.enemyPosition, context.playerPosition, ogreRayCanOccupy, 12.f);
			ai::updateSummonedGoblinVisibility(context);
			const int casterHurtFrame = caster
				? ai::updateSummonedCasterHurt(summonedCasterHurtState, deltaTime) : 0;
			const auto previousAction = context.currentAction;
			if (caster && summonedCasterHurtState.active)
			{
				context.currentAction = ai::EnemyContext::Action::Idle;
				context.moveDirection = {};
			}
			else
			{
				const auto tickStart = std::chrono::steady_clock::now();
				summonedGoblinTrees[i].tick(context, deltaTime);
				const auto tickDuration = std::chrono::duration_cast<std::chrono::microseconds>(
					std::chrono::steady_clock::now() - tickStart).count();
				evaluationLogger.recordBehaviourTreeTick(evaluationTimeSeconds, role,
					static_cast<std::uint64_t>(tickDuration));
			}
			const char* actionName = "Idle";
			switch (context.currentAction)
			{
			case ai::EnemyContext::Action::Chase: actionName = "Chase"; break;
			case ai::EnemyContext::Action::Attack: actionName = "Attack"; break;
			case ai::EnemyContext::Action::Retreat: actionName = "Retreat"; break;
			case ai::EnemyContext::Action::RangedAttack: actionName = "FireballAttack"; break;
			case ai::EnemyContext::Action::Reposition: actionName = "Reposition"; break;
			case ai::EnemyContext::Action::Approach: actionName = "Approach"; break;
			default: break;
			}
			evaluationLogger.recordAction(evaluationTimeSeconds, role, actionName,
				ai::summonedGoblinDistance(context), context.hasLineOfSight);
			evaluationLogger.recordDetection(evaluationTimeSeconds, role,
				context.playerVisible, ai::summonedGoblinDistance(context), context.hasLineOfSight);

			sf::Vector2f movement{};
			if (!caster)
			{
				const bool pathWasFailed = summonedMeleePaths[i].pathFailed;
				movement = ai::followSkeletonPath(context, summonedMeleePaths[i], deltaTime,
					dungeon, static_cast<float>(tileSize), summonedGoblinCellWalkable,
					summonedGoblinCanOccupy, 104.f,
					[&](bool success, std::uint64_t durationMicroseconds)
					{
						evaluationLogger.recordAStar(evaluationTimeSeconds, role,
							success, durationMicroseconds);
					});
				if (!pathWasFailed && summonedMeleePaths[i].pathFailed &&
					context.currentAction == ai::EnemyContext::Action::Chase)
					std::cerr << role << ": no A* path to Player; holding position.\n";
				if (movement.x != 0.f || movement.y != 0.f)
				{
					if (std::abs(movement.x) > std::abs(movement.y))
						summonedFacingRows[i] = movement.x > 0.f ? 3 : 2;
					else
						summonedFacingRows[i] = movement.y > 0.f ? 0 : 1;
				}
				const int playerHealthBeforeGoblin = playerHealth.current;
				const auto attack = ai::updateSummonedMeleeAttack(
					summonedMeleeAttacks[i],
					context.currentAction == ai::EnemyContext::Action::Attack,
					context, playerHealth, deltaTime, ogreRayCanOccupy);
				if (attack.started)
					summonedMeleeAttackIds[i] = evaluationLogger.recordCombat(
						evaluationTimeSeconds, role, "attack_attempt",
						ai::summonedGoblinDistance(context), context.hasLineOfSight,
						std::string(summonedGoblinInstanceIds[i]), "Player", "player");
				if (attack.damageApplied)
				{
					evaluationLogger.recordCombat(evaluationTimeSeconds, role, "attack_hit",
						ai::summonedGoblinDistance(context), context.hasLineOfSight,
						std::string(summonedGoblinInstanceIds[i]), "Player", "player",
						summonedMeleeAttackIds[i]);
					evaluationLogger.recordCombat(evaluationTimeSeconds, role, "damage_applied",
						ai::summonedGoblinDistance(context), context.hasLineOfSight,
						std::string(summonedGoblinInstanceIds[i]), "Player", "player",
						summonedMeleeAttackIds[i], playerHealthBeforeGoblin - playerHealth.current);
					summonedMeleeAttackIds[i] = 0;
					std::cout << role << " hit the Player for "
						<< ai::summonedMeleeGoblinDamage << " damage.\n";
				}
				if (attack.missed)
				{
					evaluationLogger.recordCombat(evaluationTimeSeconds, role, "attack_miss",
						ai::summonedGoblinDistance(context), context.hasLineOfSight,
						std::string(summonedGoblinInstanceIds[i]), "Player", "player",
						summonedMeleeAttackIds[i]);
					summonedMeleeAttackIds[i] = 0;
				}
				if (context.currentAction == ai::EnemyContext::Action::Attack)
				{
					const sf::Vector2f towardPlayer = context.playerPosition - context.enemyPosition;
					if (std::abs(towardPlayer.x) > std::abs(towardPlayer.y))
						summonedFacingRows[i] = towardPlayer.x > 0.f ? 3 : 2;
					else
						summonedFacingRows[i] = towardPlayer.y > 0.f ? 0 : 1;
				}
				const int frame = attack.active ? attack.frame : static_cast<int>(
					summonedAnimationTimes[i] * (movement.x != 0.f || movement.y != 0.f
						? walkFramesPerSecond : idleFramesPerSecond)) % animationFrameCount;
				if (!attack.active)
					summonedAnimationTimes[i] += deltaTime;
				summonedGoblinSprites[i].setTexture(attack.active ? goblinAttackTexture :
					(movement.x != 0.f || movement.y != 0.f ? goblinWalkTexture : summonedGoblinTexture));
				summonedGoblinSprites[i].setTextureRect(sf::IntRect(
					{ frame * playerFrameSize, summonedFacingRows[i] * playerFrameSize },
					{ playerFrameSize, playerFrameSize }));
				const float footOffset = (244.f - playerFrameSize / 2.f) * summonedGoblinScale;
				summonedGoblinSprites[i].setPosition({ context.enemyPosition.x,
					context.enemyPosition.y - footOffset });
				summonedGoblinGround[i] = context.enemyPosition;
			}
			else
			{
				ai::SummonedCasterAttackUpdate casterAttack{};
				if (summonedCasterHurtState.active)
				{
					// A successful Player hit interrupts charging, but not launched fireballs.
					ai::updateSummonedCasterAttack(summonedCasterState, false, deltaTime);
					summonedFacingRows[i] = summonedCasterHurtState.facingRow;
				}
				else
				{
				movement = ai::moveArcher(context, summonedCasterPath, deltaTime, dungeon,
					static_cast<float>(tileSize), summonedGoblinCellWalkable,
					summonedGoblinCanOccupy,
					[&](const sf::Vector2f& from, const sf::Vector2f& to)
					{
						return ai::hasClearLineOfSight(from, to, ogreRayCanOccupy, 12.f);
					},
					[&](bool success, std::uint64_t durationMicroseconds)
					{
						evaluationLogger.recordAStar(evaluationTimeSeconds, role,
							success, durationMicroseconds);
					}, ai::ArcherMovementSettings{
						180.f, 430.f, 300.f,
						ai::summonedCasterAttackMinimum,
						ai::summonedCasterAttackMaximum,
						ai::summonedCasterDesiredDistance
					});
					if (movement.x != 0.f || movement.y != 0.f)
						summonedFacingRows[i] = ai::summonedCasterFacingRow(
							context.enemyPosition, context.enemyPosition + movement);
					if (context.currentAction == ai::EnemyContext::Action::RangedAttack)
						summonedFacingRows[i] = ai::summonedCasterFacingRow(
							context.enemyPosition, context.playerPosition);
					casterAttack = ai::updateSummonedCasterAttack(summonedCasterState,
						context.currentAction == ai::EnemyContext::Action::RangedAttack,
						deltaTime);
				}
				if (casterAttack.released)
				{
					const sf::Vector2f origin = context.enemyPosition + sf::Vector2f{ 0.f, -35.f };
					const sf::Vector2f aimPosition = ai::predictSummonedPlayerPosition(
						origin, context.playerPosition, summonedPlayerVelocityState.velocity,
						playerVelocityReliable);
					const sf::Vector2f velocity = ai::makeSummonedFireballVelocity(
						origin, aimPosition);
					if (velocity.x != 0.f || velocity.y != 0.f)
					{
						const std::uint64_t attackId = evaluationLogger.recordCombat(
							evaluationTimeSeconds, role, "attack_attempt",
							ai::summonedGoblinDistance(context), context.hasLineOfSight,
							std::string(summonedGoblinInstanceIds[2]), "Player", "player");
						summonedFireballs.push_back(
							{ origin, velocity, 4.f, 0.f, true, false });
						summonedFireballs.back().attackId = attackId;
						evaluationLogger.recordCombat(evaluationTimeSeconds, role,
							"fireball_release", ai::summonedGoblinDistance(context),
							context.hasLineOfSight, std::string(summonedGoblinInstanceIds[2]),
							"Player", "player", attackId);
					}
				}
				const bool hurt = summonedCasterHurtState.active;
				const bool firing = casterAttack.charging || casterAttack.released;
				const sf::Texture& texture = hurt ? goblinCasterHurtTexture :
					(firing ? goblinCasterAttackTexture : (movement.x != 0.f || movement.y != 0.f
						? goblinCasterWalkTexture : goblinCasterIdleTexture));
				const int frame = hurt ? casterHurtFrame : (firing ? casterAttack.attackFrame :
					static_cast<int>(summonedAnimationTimes[i] *
						(movement.x != 0.f || movement.y != 0.f
							? walkFramesPerSecond : idleFramesPerSecond)) % 4);
				if (!hurt && !firing)
					summonedAnimationTimes[i] += deltaTime;
				summonedGoblinSprites[i].setTexture(texture);
				const sf::IntRect frameRect = summonedCasterFrameRect(frame, summonedFacingRows[i]);
				summonedGoblinSprites[i].setTextureRect(frameRect);
				summonedGoblinSprites[i].setOrigin({ frameRect.size.x / 2.f,
					frameRect.size.y / 2.f });
				const float feetOffset = (300.f - summonedCasterFrameSize / 2.f) * 0.5f;
				summonedGoblinSprites[i].setPosition({ context.enemyPosition.x,
					context.enemyPosition.y - feetOffset });
				summonedGoblinGround[i] = context.enemyPosition;
			}
		}
		const auto fireballCanOccupy = [&](const sf::Vector2f& center)
		{
			return ai::isFootprintClear({ center.x, center.y + 4.f }, 8.f, 8.f,
				dungeon, static_cast<float>(tileSize),
				[](TileType tile) { return isWalkable(tile); }) &&
				propCollisionFree({ center.x, center.y + 4.f }, 8.f, 8.f);
		};
		if (summonedGoblinSprites.size() == 3 && playerHealth.current > 0)
		{
			const int fireballHits = ai::updateSummonedFireballs(summonedFireballs,
				deltaTime, playerGroundPosition, playerColliderWidth,
				playerColliderHeight, playerHealth, fireballCanOccupy);
			for (int hit = 0; hit < fireballHits; ++hit)
				std::cout << "Goblin Caster hit the Player for "
					<< ai::summonedCasterDamage << " damage.\n";
			for (ai::SummonedFireball& fireball : summonedFireballs)
			{
				if (fireball.active || fireball.outcomeReported)
					continue;
				if (fireball.hitPlayer)
				{
					evaluationLogger.recordCombat(evaluationTimeSeconds, "Goblin Caster",
						"fireball_hit", 0.f, false,
						std::string(summonedGoblinInstanceIds[2]), "Player", "player",
						fireball.attackId);
					evaluationLogger.recordCombat(evaluationTimeSeconds, "Goblin Caster",
						"damage_applied", 0.f, false,
						std::string(summonedGoblinInstanceIds[2]), "Player", "player",
						fireball.attackId, fireball.damageApplied);
				}
				else if (fireball.blockedByWorld)
					evaluationLogger.recordCombat(evaluationTimeSeconds, "Goblin Caster",
						"fireball_blocked", 0.f, false,
						std::string(summonedGoblinInstanceIds[2]), "WorldObstacle", {},
						fireball.attackId);
				else
					evaluationLogger.recordCombat(evaluationTimeSeconds, "Goblin Caster",
						"fireball_miss", 0.f, false,
						std::string(summonedGoblinInstanceIds[2]), "Player", "player",
						fireball.attackId);
				fireball.outcomeReported = true;
			}
		}
		summonedFireballs.erase(std::remove_if(summonedFireballs.begin(),
			summonedFireballs.end(), [](const ai::SummonedFireball& fireball)
			{ return !fireball.active; }), summonedFireballs.end());

		archerAnimationTime += deltaTime;
		const float archerFps = archerIsWalking && !archerAttackUpdate.animationActive
			? walkFramesPerSecond : idleFramesPerSecond;
		const int archerFrame = static_cast<int>(archerAnimationTime * archerFps) %
			animationFrameCount;
		if (archerAttackUpdate.animationActive)
		{
			enemies[1].sprite.setTexture(archerAttackTexture);
			enemies[1].sprite.setTextureRect(sf::IntRect(
				{ archerAttackUpdate.frame * playerFrameSize, archerFacingRow * playerFrameSize },
				{ playerFrameSize, playerFrameSize }));
		}
		else
		{
			enemies[1].sprite.setTexture(archerIsWalking ? archerWalkTexture : enemies[1].texture);
			enemies[1].sprite.setTextureRect(sf::IntRect(
				{ archerFrame * playerFrameSize, archerFacingRow * playerFrameSize },
				{ playerFrameSize, playerFrameSize }));
		}

		// Keep the sprite's feet aligned with its ground position.
		constexpr float skeletonScale = 0.8f;
		constexpr float skeletonFootOffset = (skeletonFootYInFrame - playerFrameSize / 2.f) * skeletonScale;
		enemies[0].sprite.setPosition({
			skeletonContext.enemyPosition.x,
			skeletonContext.enemyPosition.y - skeletonFootOffset
		});

		if (skeletonIsWalking)
		{
			if (std::abs(skeletonMovement.x) > std::abs(skeletonMovement.y))
				skeletonFacingRow = skeletonMovement.x > 0.f ? 3 : 2;
			else
				skeletonFacingRow = skeletonMovement.y > 0.f ? 0 : 1;
		}
		if (attackUpdate.animationActive)
		{
			enemies[0].sprite.setTexture(skeletonAttackTexture);
			enemies[0].sprite.setTextureRect(sf::IntRect(
				{ attackUpdate.frame * playerFrameSize, skeletonFacingRow * playerFrameSize },
				{ playerFrameSize, playerFrameSize }));
		}
		else
		{
			skeletonAnimationTime += deltaTime;
			const float skeletonFps = skeletonIsWalking ? walkFramesPerSecond : idleFramesPerSecond;
			const int skeletonFrame = static_cast<int>(skeletonAnimationTime * skeletonFps) % animationFrameCount;
			enemies[0].sprite.setTexture(skeletonIsWalking ? skeletonWalkTexture : enemies[0].texture);
			enemies[0].sprite.setTextureRect(sf::IntRect(
				{ skeletonFrame * playerFrameSize, skeletonFacingRow * playerFrameSize },
				{ playerFrameSize, playerFrameSize }));
		}

		if (playerAttackUpdate.animationActive)
		{
			player.setTexture(playerAttackTexture);
			player.setTextureRect(sf::IntRect(
				{ playerAttackUpdate.frame * playerFrameSize,
					playerAttackUpdate.facingRow * playerFrameSize },
				{ playerFrameSize, playerFrameSize }));
		}
		else
		{
			const bool isWalking = newPosition.x != oldPosition.x || newPosition.y != oldPosition.y;
			animationTime += deltaTime;
			const float animationFramesPerSecond = isWalking ? walkFramesPerSecond : idleFramesPerSecond;
			const int frame = static_cast<int>(animationTime * animationFramesPerSecond) % animationFrameCount;
			player.setTexture(isWalking ? playerWalkTexture : playerIdleTexture);
			player.setTextureRect(sf::IntRect(
				{ frame * playerFrameSize, facingRow * playerFrameSize },
				{ playerFrameSize, playerFrameSize }));
		}
		gameSession.update(playerHealth, enemyHealth, summonedGoblinHealth);
		std::uint64_t enemiesDefeated = 0;
		for (const ai::EnemyHealth& health : enemyHealth)
			enemiesDefeated += health.isDefeated() ? 1 : 0;
		if (summonedGoblinSprites.size() == summonedGoblinHealth.size())
		{
			for (const ai::EnemyHealth& health : summonedGoblinHealth)
				enemiesDefeated += health.isDefeated() ? 1 : 0;
		}
		const std::uint64_t enemiesSpawned = enemyHealth.size() +
			(summonedGoblinSprites.size() == summonedGoblinHealth.size()
				? summonedGoblinSprites.size() : 0);
		evaluationLogger.updateTrialState(evaluationTimeSeconds, playerHealth.current,
			enemiesDefeated, enemiesSpawned);
		if (gameSession.gameOver)
			evaluationLogger.finalizeTrial(evaluationTimeSeconds,
				evaluation::TrialOutcome::GameOver);
		else if (gameSession.victory)
			evaluationLogger.finalizeTrial(evaluationTimeSeconds,
				evaluation::TrialOutcome::Victory);

		const sf::Vector2f viewSize = camera.getSize();
		sf::Vector2f cameraCenter = player.getPosition();
		cameraCenter.x = std::clamp(cameraCenter.x, viewSize.x / 2.f,
			dungeonWorldWidth - viewSize.x / 2.f);
		cameraCenter.y = std::clamp(cameraCenter.y, viewSize.y / 2.f,
			dungeonWorldHeight - viewSize.y / 2.f);
		camera.setCenter(cameraCenter);
		if (traceOgreFrames)
		{
			const ai::OgreFrameSample sample{
				ogreContext.enemyPosition,
				enemies[2].sprite.getPosition(),
				cameraCenter
			};
			if (!hasPreviousOgreFrame)
				std::clog << "OGRE_FRAME_HEADER,time_s,action_id,facing_row,frame,"
					"ground_dx,ground_dy,sprite_dx,sprite_dy,camera_dx,camera_dy,"
					"screen_dx,screen_dy (world units)\n";
			if (hasPreviousOgreFrame)
			{
				const ai::OgreFrameMotion motion = ai::measureOgreFrameMotion(
					previousOgreFrame, sample);
				std::clog << "OGRE_FRAME," << evaluationTimeSeconds << ','
					<< static_cast<int>(ogreContext.currentAction) << ','
					<< ogreLocomotion.facingRow << ',' << ogreRenderedFrame << ','
					<< motion.groundDelta.x << ',' << motion.groundDelta.y << ','
					<< motion.spriteDelta.x << ',' << motion.spriteDelta.y << ','
					<< motion.cameraDelta.x << ',' << motion.cameraDelta.y << ','
					<< motion.screenDelta.x << ',' << motion.screenDelta.y << '\n';
			}
			previousOgreFrame = sample;
			hasPreviousOgreFrame = true;
		}
		window.setView(camera);

		window.clear();
		for (int row = 0; row < tilesDown; ++row)
		{
			for (int column = 0; column < tilesAcross; ++column)
			{
				const sf::Vector2f tilePosition{
					static_cast<float>(column * tileSize),
					static_cast<float>(row * tileSize)
				};
				floorTile.setPosition(tilePosition);
				window.draw(floorTile);
				if (dungeon[row][column] == TileType::Wall)
				{
					drawConnectedWallTile(window, wallTexture, dungeon,
						row, column, tilePosition, static_cast<float>(tileSize));
					continue;
				}

			}
		}

		struct DepthItem
		{
			sf::Sprite* sprite;
			float groundY;
		};
		std::vector<DepthItem> depthItems;
		depthItems.reserve(props.size() + enemies.size() + summonedGoblinSprites.size() + 1);
		if (ogreSummonState.sequenceActive || ogreSummonState.circleVisible)
		{
			window.draw(summoningCircle);
		}
		for (WorldProp& prop : props)
		{
			if (prop.blocksMovement)
				depthItems.push_back({ &prop.sprite, prop.groundPosition.y });
			else
				window.draw(prop.sprite);
		}
		depthItems.push_back({ &player, playerGroundPosition.y });
		for (std::size_t i = 0; i < enemies.size(); ++i)
		{
			if (!ai::shouldRenderEnemy(enemyHealth[i]))
				continue;
			const float enemyGroundY = i == 2 ? ogreContext.enemyPosition.y :
				enemies[i].sprite.getTransform().transformPoint(
					{ playerFrameSize / 2.f, skeletonFootYInFrame }).y;
			depthItems.push_back({ &enemies[i].sprite, enemyGroundY });
		}
		for (std::size_t i = 0; i < summonedGoblinSprites.size(); ++i)
		{
			if (!ai::shouldRenderEnemy(summonedGoblinHealth[i]))
				continue;
			depthItems.push_back({ &summonedGoblinSprites[i], summonedGoblinGround[i].y });
		}
		std::stable_sort(depthItems.begin(), depthItems.end(),
			[](const DepthItem& left, const DepthItem& right)
			{
				return left.groundY < right.groundY;
			});
		for (const DepthItem& item : depthItems)
			window.draw(*item.sprite);
		if (summonedGoblinSprites.size() == 3 && summonedCasterState.charging &&
			ai::shouldRenderEnemy(summonedGoblinHealth[2]))
		{
			const int sourceX = static_cast<int>(std::lround(
				summonedCasterState.chargeFrame * 409.6f));
			sf::Sprite chargeVisual(goblinChargeTexture,
				sf::IntRect({ sourceX, 512 }, { 410, 1024 }));
			chargeVisual.setOrigin({ 205.f, 1024.f });
			chargeVisual.setScale({ 0.28f, 0.14f });
			chargeVisual.setPosition(summonedGoblinGround[2]);
			window.draw(chargeVisual);
		}
		for (const ai::SummonedFireball& fireball : summonedFireballs)
		{
			const int frame = static_cast<int>(fireball.elapsed * 12.f) % 5;
			const int sourceX = static_cast<int>(std::lround(frame * 409.6f));
			sf::Sprite fireballSprite(fireballTexture,
				sf::IntRect({ sourceX, 768 }, { 410, 512 }));
			fireballSprite.setOrigin({ 205.f, 256.f });
			fireballSprite.setScale({ 0.13f, 0.13f });
			fireballSprite.setPosition(fireball.position);
			const float angle = std::atan2(fireball.velocity.y, fireball.velocity.x) *
				180.f / 3.1415926535f;
			fireballSprite.setRotation(sf::degrees(angle));
			window.draw(fireballSprite);
		}
		for (std::size_t i = 0; i < enemies.size(); ++i)
		{
			if (!ai::shouldRenderEnemy(enemyHealth[i]))
				continue;
			const float barWidth = 72.f * enemySpawns[i].scale;
			const float barHeight = 7.f;
			const sf::Vector2f barAnchor = enemies[i].sprite.getTransform().transformPoint(
				{ playerFrameSize / 2.f, 52.f });
			const sf::Vector2f barPosition = i == 2
				? sf::Vector2f{ ogreContext.enemyPosition.x - barWidth / 2.f,
					ogreContext.enemyPosition.y - 215.f }
				: sf::Vector2f{ barAnchor.x - barWidth / 2.f, barAnchor.y - 14.f };
			enemyHealthBackgrounds[i].setSize({ barWidth, barHeight });
			enemyHealthBackgrounds[i].setPosition(barPosition);
			enemyHealthBars[i].setSize({ barWidth * enemyHealth[i].current /
				static_cast<float>(enemyHealth[i].maximum), barHeight });
			enemyHealthBars[i].setPosition(barPosition);
			window.draw(enemyHealthBackgrounds[i]);
			window.draw(enemyHealthBars[i]);
		}
		for (std::size_t i = 0; i < summonedGoblinSprites.size(); ++i)
		{
			if (!ai::shouldRenderEnemy(summonedGoblinHealth[i]))
				continue;
			sf::RectangleShape background({ 30.f, 5.f });
			background.setFillColor(sf::Color(40, 20, 20));
			background.setPosition({ summonedGoblinGround[i].x - 15.f,
				summonedGoblinGround[i].y - (i == 2 ? 150.f : 140.f * summonedGoblinScale) });
			sf::RectangleShape bar({ 30.f * summonedGoblinHealth[i].current /
				static_cast<float>(summonedGoblinHealth[i].maximum), 5.f });
			bar.setFillColor(sf::Color(210, 55, 50));
			bar.setPosition(background.getPosition());
			window.draw(background);
			window.draw(bar);
		}
		for (const ai::ArcherProjectile& projectile : archerProjectiles)
		{
			const float angle = std::atan2(projectile.velocity.y, projectile.velocity.x) *
				180.f / 3.1415926535f;
			arrowVisual.setPosition(projectile.position);
			arrowVisual.setRotation(sf::degrees(angle));
			window.draw(arrowVisual);
		}

		window.setView(window.getDefaultView());
		window.draw(hudPanel);
		window.draw(healthBarBackground);
		healthBar.setSize({ 280.f * playerHealth.current / ai::PlayerHealth::maximum, 24.f });
		window.draw(healthBar);
		if (uiFontLoaded)
		{
			healthLabel.setString("Player HP: " + std::to_string(playerHealth.current) + " / 100");
			window.draw(healthLabel);
		}
		if (gameSession.isPaused())
		{
			sf::RectangleShape defeatOverlay({ static_cast<float>(windowWidth),
				static_cast<float>(windowHeight) });
			defeatOverlay.setFillColor(sf::Color(0, 0, 0, 185));
			window.draw(defeatOverlay);
			if (uiFontLoaded)
			{
				window.draw(gameSession.gameOver ? gameOverTitle : victoryTitle);
				window.draw(restartPrompt);
			}
		}
		window.display();
	}
}
