#pragma once

// What a person sees on the screens of the game, as JSON, and the orders they can give there
// that have no command of their own in CvGame::HandlePipeCommand.
// All of it is for the active player, limited to what that player can see.
// See "Views and orders" in docs/protocol-v2.md in llm-civ.

#include <string>

namespace PipeViews
{
	// The fields of a command. A missing number is -1, a missing text is empty.
	struct Request
	{
		std::string type;
		std::string action; // what to do, as listed by the matching get_ command
		std::string yield;  // the currency of a purchase: gold or faith
		std::string topic;  // what to bring up with a leader
		int iPlayer;
		int iUnit;
		int iCity;
		int iX;
		int iY;
		int iUnitType;
		int iBuildingType;
		int iConnection;
		int iLimit;
		int iAboutPlayer;
		int iQuestion;
		int iAnswer;
		int iStatement;
	};

	// True if this file answers the command. Then body holds the fields of the reply,
	// each with a comma in front, to go after the type and the request_id.
	bool Handle(const Request& request, std::string& body);

	// The name of a civilization, if the active player knows it
	std::string PlayerName(PlayerTypes ePlayer);

	// The yields of a tile as the active player sees them, without the zeroes: {"food":2,"gold":1}
	std::string TileYields(CvPlot* pPlot);

	// What the tooltip of an item says. Each returns fields with a comma in front, for a reply that lists the item.
	std::string UnitFacts(UnitTypes eUnit, CvCity* pCity);
	std::string BuildingFacts(BuildingTypes eBuilding, CvCity* pCity);
	std::string Help(const char* szHelpKey);

	// How many turns this worker needs for a build, and what it changes about the yields of the tile
	std::string BuildFacts(BuildTypes eBuild, CvPlot* pPlot, CvUnit* pUnit);

	// The strength of a unit, whether it acts by itself, and the tiles that it can fire at now
	std::string UnitState(CvUnit* pUnit);

	// Counts that show whether a civilization gets anywhere: cleared fog, treasury, units, improved tiles.
	// For the log of a run. The agent must not see them for other civilizations.
	std::string Progress(PlayerTypes ePlayer);

	// Military units at war with the active player, barbarians included, that it sees now
	int VisibleEnemies();

	// Why the game refuses an order, in words: what a person sees from the greyed button and the marked tiles
	std::string WhyNoRangedAttack(const CvUnit* pUnit, int iX, int iY);
	std::string WhyNoHeal(const CvUnit* pUnit);

	// Can the unit walk or sail to a tile, as far as the player knows the map, from where it sees something new?
	bool HasSomethingToExplore(const CvUnit* pUnit);
}
