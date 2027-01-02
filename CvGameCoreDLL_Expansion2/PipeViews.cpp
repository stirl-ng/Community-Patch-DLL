// PipeViews.cpp - screens of the game as JSON, and the orders that belong to them

#include "CvGameCoreDLLPCH.h"
#include "PipeViews.h"
#include "CvAStar.h"
#include "CvEconomicAI.h"
#include "PipeDiplomacy.h"
#include "GameStatePipe.h"
#include "CvGame.h"
#include "CvGameCoreUtils.h"
#include "CvCityCitizens.h"
#include "CvCultureClasses.h"
#include "CvDiplomacyAI.h"
#include "CvInfos.h"
#include "CvInternalGameCoreUtils.h"
#include "CvMap.h"
#include "CvMinorCivAI.h"
#include "CvPlayerAI.h"
#include "CvTeam.h"
#include "CvTradeClasses.h"
#include "CvTypes.h"
#include "CvVotingClasses.h"

#include <algorithm>
#include <sstream>
#include <vector>

// must be included after all other headers
#include "LintFree.h"

namespace
{
	// Writes JSON and keeps track of the commas
	class Json
	{
	public:
		Json() : m_bComma(false) {}

		Json& Key(const char* szKey)
		{
			Comma();
			m_os << "\"" << szKey << "\":";
			m_bComma = false;
			return *this;
		}
		Json& Open(char c)
		{
			Comma();
			m_os << c;
			m_bComma = false;
			return *this;
		}
		Json& Close(char c)
		{
			m_os << c;
			m_bComma = true;
			return *this;
		}
		void Int(int iValue)
		{
			Comma();
			m_os << iValue;
			m_bComma = true;
		}
		void Int(const char* szKey, int iValue) { Key(szKey).Int(iValue); }
		void Bool(const char* szKey, bool bValue) { Raw(szKey, bValue ? "true" : "false"); }
		void Text(const char* szKey, const std::string& value) { Raw(szKey, "\"" + PipeJson::Escape(value) + "\""); }
		void Text(const std::string& value)
		{
			Comma();
			m_os << "\"" << PipeJson::Escape(value) << "\"";
			m_bComma = true;
		}
		// Finished fields, each with a comma in front. The object must have a field before them.
		void Fields(const std::string& json) { m_os << json; }
		void Raw(const char* szKey, const std::string& json)
		{
			Key(szKey);
			m_os << json;
			m_bComma = true;
		}
		std::string Str() const { return m_os.str(); }

	private:
		void Comma()
		{
			if (m_bComma)
				m_os << ",";
		}
		std::ostringstream m_os;
		bool m_bComma;
	};

	// The yields that a person sees in the game without any mod options
	const struct { YieldTypes eYield; const char* szName; } YIELDS[] =
	{
		{ YIELD_FOOD, "food" }, { YIELD_PRODUCTION, "production" }, { YIELD_GOLD, "gold" },
		{ YIELD_SCIENCE, "science" }, { YIELD_CULTURE, "culture" }, { YIELD_FAITH, "faith" },
	};
	const int NUM_YIELDS = sizeof(YIELDS) / sizeof(YIELDS[0]);

	std::string Str(const char* szText)
	{
		return szText ? szText : "";
	}

	std::string Localized(const char* szKey)
	{
		return (szKey && szKey[0] != '\0') ? Str(GetLocalizedText(szKey).c_str()) : "";
	}

	PlayerTypes Me()
	{
		return GC.getGame().getActivePlayer();
	}

	TeamTypes MyTeam()
	{
		return GC.getGame().getActiveTeam();
	}

	bool Knows(PlayerTypes ePlayer)
	{
		const TeamTypes eTeam = GET_PLAYER(ePlayer).getTeam();
		return eTeam == MyTeam() || GET_PLAYER(ePlayer).isBarbarian() || GET_TEAM(MyTeam()).isHasMet(eTeam);
	}

	std::string UnitName(UnitTypes eUnit)
	{
		CvUnitEntry* pInfo = eUnit >= 0 ? GC.getUnitInfo(eUnit) : NULL;
		return pInfo ? Str(pInfo->GetDescription()) : "";
	}

	std::string BuildingName(BuildingTypes eBuilding)
	{
		CvBuildingEntry* pInfo = eBuilding >= 0 ? GC.getBuildingInfo(eBuilding) : NULL;
		return pInfo ? Str(pInfo->GetDescription()) : "";
	}

	std::string TechName(int iTech)
	{
		CvTechEntry* pInfo = iTech >= 0 ? GC.getTechInfo(static_cast<TechTypes>(iTech)) : NULL;
		return pInfo ? Str(pInfo->GetDescription()) : "";
	}

	std::string Success()
	{
		return ",\"success\":true";
	}

	std::string Refuse(const char* szCode, const std::string& message)
	{
		return std::string(",\"success\":false,\"error\":{\"code\":\"") + szCode + "\",\"message\":\"" + PipeJson::Escape(message) + "\"}";
	}

	// The part of a finished object that goes after the first fields of the reply
	std::string Fields(const Json& json)
	{
		const std::string text = json.Str();
		return text.empty() ? text : "," + text;
	}

	CvCity* MyCity(int iCity)
	{
		return GET_PLAYER(Me()).getCity(iCity);
	}

	// --- Foreign units and cities -----------------------------------------------

	void Owner(Json& json, PlayerTypes eOwner)
	{
		const CvPlayer& kOwner = GET_PLAYER(eOwner);
		json.Int("player_id", eOwner);
		json.Text("owner_name", PipeViews::PlayerName(eOwner));
		json.Bool("at_war", GET_TEAM(MyTeam()).isAtWar(kOwner.getTeam()));
	}

	std::string ForeignPresence()
	{
		Json json;
		json.Int("map_width", GC.getMap().getGridWidth());
		json.Bool("map_wraps_x", GC.getMap().isWrapX());
		json.Key("units").Open('[');
		for (int iPlayer = 0; iPlayer < MAX_PLAYERS; iPlayer++)
		{
			const PlayerTypes ePlayer = static_cast<PlayerTypes>(iPlayer);
			CvPlayer& kPlayer = GET_PLAYER(ePlayer);
			if (!kPlayer.isAlive() || kPlayer.getTeam() == MyTeam())
				continue;
			int iLoop = 0;
			for (CvUnit* pUnit = kPlayer.firstUnit(&iLoop); pUnit != NULL; pUnit = kPlayer.nextUnit(&iLoop))
			{
				if (pUnit->isDelayedDeath() || pUnit->isCargo() || !pUnit->plot() || !pUnit->plot()->isVisible(MyTeam()) || pUnit->isInvisible(MyTeam(), false))
					continue;
				json.Open('{');
				Owner(json, ePlayer);
				json.Text("name", Str(pUnit->getName().c_str()));
				json.Int("x", pUnit->getX());
				json.Int("y", pUnit->getY());
				json.Int("hit_points", pUnit->GetCurrHitPoints());
				json.Int("max_hit_points", pUnit->GetMaxHitPoints());
				json.Int("strength", pUnit->GetBaseCombatStrength());
				json.Int("ranged_strength", pUnit->GetBaseRangedCombatStrength());
				json.Bool("is_combat_unit", pUnit->IsCombatUnit());
				json.Bool("is_embarked", pUnit->isEmbarked());
				json.Close('}');
			}
		}
		json.Close(']');

		json.Key("cities").Open('[');
		for (int iPlayer = 0; iPlayer < MAX_PLAYERS; iPlayer++)
		{
			const PlayerTypes ePlayer = static_cast<PlayerTypes>(iPlayer);
			CvPlayer& kPlayer = GET_PLAYER(ePlayer);
			if (!kPlayer.isAlive() || kPlayer.getTeam() == MyTeam())
				continue;
			int iLoop = 0;
			for (CvCity* pCity = kPlayer.firstCity(&iLoop); pCity != NULL; pCity = kPlayer.nextCity(&iLoop))
			{
				if (!pCity->isRevealed(MyTeam(), false, false))
					continue;
				const bool bVisible = pCity->plot()->isVisible(MyTeam());
				json.Open('{');
				Owner(json, ePlayer);
				json.Text("name", Str(pCity->getName()));
				json.Int("x", pCity->getX());
				json.Int("y", pCity->getY());
				json.Bool("is_capital", pCity->isCapital());
				json.Bool("is_city_state", kPlayer.isMinorCiv());
				json.Bool("is_visible", bVisible);
				if (bVisible)
				{
					json.Int("population", pCity->getPopulation());
					json.Int("strength", pCity->getStrengthValue());
					json.Int("hit_points", pCity->GetMaxHitPoints() - pCity->getDamage());
					json.Int("max_hit_points", pCity->GetMaxHitPoints());
				}
				json.Close('}');
			}
		}
		json.Close(']');
		return Fields(json);
	}

	// --- Unit actions -----------------------------------------------------------

	struct Target
	{
		int iX;
		int iY;
		int iData1; // what the mission takes
		int iData2;
		int iConnection; // trade routes only
		std::string label;
		std::string yields;
	};

	struct Action
	{
		Action() : eMission(NO_MISSION), eCommand(NO_COMMAND), iData(-1), bAnyTarget(false) {}
		std::string id;
		std::string name;
		std::string help;
		std::string note;
		MissionTypes eMission;
		CommandTypes eCommand;
		int iData;
		bool bAnyTarget; // takes a tile, but too many to list
		std::vector<Target> targets;
	};

	Target MakeTarget(int iX, int iY)
	{
		Target target;
		target.iX = target.iData1 = iX;
		target.iY = target.iData2 = iY;
		target.iConnection = -1;
		return target;
	}

	// Missions that are not in the list of simple buttons: those that take a target,
	// those with a command of their own, and animations
	bool IsSimpleMission(MissionTypes eMission)
	{
		return eMission != NO_MISSION &&
			eMission != CvTypes::getMISSION_MOVE_TO() && eMission != CvTypes::getMISSION_ROUTE_TO() &&
			eMission != CvTypes::getMISSION_MOVE_TO_UNIT() && eMission != CvTypes::getMISSION_SWAP_UNITS() &&
			eMission != CvTypes::getMISSION_BUILD() && eMission != CvTypes::getMISSION_AIRLIFT() &&
			eMission != CvTypes::getMISSION_NUKE() && eMission != CvTypes::getMISSION_PARADROP() &&
			eMission != CvTypes::getMISSION_AIR_SWEEP() && eMission != CvTypes::getMISSION_REBASE() &&
			eMission != CvTypes::getMISSION_RANGE_ATTACK() && eMission != CvTypes::getMISSION_ESTABLISH_TRADE_ROUTE() &&
			eMission != CvTypes::getMISSION_CHANGE_TRADE_UNIT_HOME_CITY() && eMission != CvTypes::getMISSION_CHANGE_ADMIRAL_PORT();
	}

	Action MissionAction(MissionTypes eMission)
	{
		Action action;
		action.eMission = eMission;
		CvMissionInfo* pInfo = GC.getMissionInfo(eMission);
		if (pInfo)
		{
			action.id = Str(pInfo->GetType());
			action.name = Str(pInfo->GetDescription());
			action.help = Localized(pInfo->getHelp());
		}
		return action;
	}

	void AddIfTargets(std::vector<Action>& actions, const Action& action)
	{
		if (!action.targets.empty())
			actions.push_back(action);
	}

	void AddTradeRoutes(std::vector<Action>& actions, CvUnit* pUnit)
	{
		CvPlot* pPlot = pUnit->plot();
		if (!pUnit->canMakeTradeRoute(pPlot))
			return;
		GC.getGame().GetGameTrade()->InvalidateTradePathCache(pUnit->getOwner());

		static const char* const CONNECTIONS[NUM_TRADE_CONNECTION_TYPES] = { "international", "food", "production", "wonder resource", "internal gold" };
		CvPlayerTrade* pTrade = GET_PLAYER(pUnit->getOwner()).GetTrade();
		CvCity* pOrigin = pPlot->getPlotCity();
		Action action = MissionAction(CvTypes::getMISSION_ESTABLISH_TRADE_ROUTE());

		for (int iPlayer = 0; iPlayer < MAX_CIV_PLAYERS; iPlayer++)
		{
			CvPlayer& kPlayer = GET_PLAYER(static_cast<PlayerTypes>(iPlayer));
			if (!kPlayer.isAlive())
				continue;
			int iLoop = 0;
			for (CvCity* pCity = kPlayer.firstCity(&iLoop); pCity != NULL; pCity = kPlayer.nextCity(&iLoop))
			{
				for (int iConnection = 0; iConnection < NUM_TRADE_CONNECTION_TYPES; iConnection++)
				{
					const TradeConnectionType eConnection = static_cast<TradeConnectionType>(iConnection);
					if (!pUnit->canMakeTradeRouteAt(pPlot, pCity->getX(), pCity->getY(), eConnection))
						continue;
					TradeConnection connection;
					connection.SetCities(pOrigin, pCity);
					connection.m_eDomain = pUnit->getDomainType();
					connection.m_eConnectionType = eConnection;

					Json yields;
					yields.Open('{');
					for (int i = 0; i < NUM_YIELDS; i++)
					{
						const bool bInternal = eConnection != TRADE_CONNECTION_INTERNATIONAL;
						const int iMine = pTrade->GetTradeConnectionValueTimes100(connection, YIELDS[i].eYield, true);
						const int iTheirs = kPlayer.GetTrade()->GetTradeConnectionValueTimes100(connection, YIELDS[i].eYield, false);
						if (iMine != 0)
							yields.Int((std::string(bInternal ? "origin_" : "your_") + YIELDS[i].szName + "_times100").c_str(), iMine);
						if (iTheirs != 0)
							yields.Int((std::string(bInternal ? "destination_" : "their_") + YIELDS[i].szName + "_times100").c_str(), iTheirs);
					}
					yields.Close('}');

					Target target = MakeTarget(pCity->getX(), pCity->getY());
					target.iData1 = pCity->plot()->GetPlotIndex();
					target.iData2 = iConnection;
					target.iConnection = iConnection;
					target.label = Str(pCity->getName()) + " (" + PipeViews::PlayerName(pCity->getOwner()) + "), " + CONNECTIONS[iConnection];
					target.yields = yields.Str();
					action.targets.push_back(target);
				}
			}
		}
		AddIfTargets(actions, action);
	}

	// Actions that take a tile, with each tile that the game accepts now
	void AddTargeted(std::vector<Action>& actions, CvUnit* pUnit)
	{
		CvPlot* pHere = pUnit->plot();
		const bool bAir = pUnit->getDomainType() == DOMAIN_AIR;
		const bool bStrike = pUnit->canRangeStrike();
		const bool bNuke = pUnit->canNuke();
		const bool bDrop = pUnit->getDropRange() > 0 && pUnit->canParadrop(pHere, false);
		const bool bLift = pUnit->canAirlift(pHere);
		const bool bHome = pUnit->canChangeTradeUnitHomeCity(pHere);
		const bool bPort = pUnit->canChangeAdmiralPort(pHere);

		Action strike = MissionAction(CvTypes::getMISSION_RANGE_ATTACK());
		Action nuke = MissionAction(CvTypes::getMISSION_NUKE());
		Action drop = MissionAction(CvTypes::getMISSION_PARADROP());
		Action lift = MissionAction(CvTypes::getMISSION_AIRLIFT());
		Action home = MissionAction(CvTypes::getMISSION_CHANGE_TRADE_UNIT_HOME_CITY());
		Action port = MissionAction(CvTypes::getMISSION_CHANGE_ADMIRAL_PORT());
		Action rebase = MissionAction(CvTypes::getMISSION_REBASE());
		Action sweep = MissionAction(CvTypes::getMISSION_AIR_SWEEP());

		if (bAir || bStrike || bNuke || bDrop || bLift || bHome || bPort)
		{
			for (int i = 0; i < GC.getMap().numPlots(); i++)
			{
				CvPlot* pPlot = GC.getMap().plotByIndexUnchecked(i);
				if (!pPlot->isRevealed(MyTeam()))
					continue;
				const int iX = pPlot->getX();
				const int iY = pPlot->getY();
				Target target = MakeTarget(iX, iY);
				if (pPlot->getPlotCity())
					target.label = Str(pPlot->getPlotCity()->getName());

				if (bStrike && pUnit->canRangeStrikeAt(iX, iY))
					strike.targets.push_back(target);
				if (bNuke && pUnit->canNukeAt(pHere, iX, iY))
					nuke.targets.push_back(target);
				if (bDrop && pUnit->canParadropAt(pHere, iX, iY))
					drop.targets.push_back(target);
				if (bLift && pUnit->canAirliftAt(pHere, iX, iY))
					lift.targets.push_back(target);
				if (bHome && pUnit->canChangeTradeUnitHomeCityAt(pHere, iX, iY))
					home.targets.push_back(target);
				if (bPort && pUnit->canChangeAdmiralPortAt(pHere, iX, iY))
					port.targets.push_back(target);
				if (bAir && pUnit->canRebaseAt(iX, iY))
					rebase.targets.push_back(target);
				if (bAir && pUnit->canAirSweepAt(iX, iY))
					sweep.targets.push_back(target);
			}
		}
		AddIfTargets(actions, strike);
		AddIfTargets(actions, nuke);
		AddIfTargets(actions, drop);
		AddIfTargets(actions, lift);
		AddIfTargets(actions, home);
		AddIfTargets(actions, port);
		AddIfTargets(actions, rebase);
		AddIfTargets(actions, sweep);

		if (pUnit->GetBestBuildRouteForRoadTo(pHere) != NO_ROUTE)
		{
			Action route = MissionAction(CvTypes::getMISSION_ROUTE_TO());
			route.bAnyTarget = true;
			actions.push_back(route);
		}
	}

	// The buttons of the unit panel that can be pressed now
	std::vector<Action> Actions(CvUnit* pUnit)
	{
		std::vector<Action> actions;
		const CvPlayer& kPlayer = GET_PLAYER(pUnit->getOwner());
		for (int i = 0; i < GC.getNumActionInfos(); i++)
		{
			CvActionInfo* pInfo = GC.getActionInfo(i);
			if (!pInfo || !pInfo->isVisible())
				continue;
			const MissionTypes eMission = static_cast<MissionTypes>(pInfo->getMissionType());
			const CommandTypes eCommand = static_cast<CommandTypes>(pInfo->getCommandType());

			Action action;
			if (IsSimpleMission(eMission) && pUnit->CanStartMission(eMission, pInfo->getMissionData(), -1, pUnit->plot()))
			{
				action.eMission = eMission;
				action.iData = pInfo->getMissionData();
			}
			else if (eCommand != NO_COMMAND && eCommand != COMMAND_PROMOTION && eCommand != COMMAND_HOTKEY && pUnit->canDoCommand(eCommand, pInfo->getCommandData(), -1))
			{
				action.eCommand = eCommand;
				action.iData = pInfo->getCommandData();
				if (eCommand == COMMAND_UPGRADE)
				{
					std::ostringstream os;
					os << "Becomes " << UnitName(pUnit->GetUpgradeUnitType()) << " for " << pUnit->upgradePrice(pUnit->GetUpgradeUnitType())
						<< " gold. You have " << kPlayer.GetTreasury()->GetGold() << ".";
					action.note = os.str();
				}
			}
			else
				continue;

			if (eMission == CvTypes::getMISSION_HURRY() && action.eMission != NO_MISSION)
			{
				std::ostringstream os;
				os << "Adds " << pUnit->getHurryProduction(pUnit->plot()) << " production.";
				action.note = os.str();
			}
			action.id = Str(pInfo->GetType());
			action.name = Str(pInfo->GetDescription());
			action.help = Localized(pInfo->GetHelp());
			actions.push_back(action);
		}
		AddTargeted(actions, pUnit);
		AddTradeRoutes(actions, pUnit);
		return actions;
	}

	// The unit, if the active player can give it orders now. Otherwise fills in the refusal.
	CvUnit* MyUnit(int iUnit, std::string& body)
	{
		CvUnit* pUnit = iUnit >= 0 ? GET_PLAYER(Me()).getUnit(iUnit) : NULL;
		if (!pUnit || pUnit->isDelayedDeath())
		{
			body = Refuse("UNIT_NOT_FOUND", "You have no such unit");
			return NULL;
		}
		if (pUnit->IsBusy())
		{
			body = Refuse("UNIT_BUSY", "The unit is still moving or fighting");
			return NULL;
		}
		return pUnit;
	}

	// Why the upgrade button is grey, as its tooltip says. Empty if there is no such button or it works.
	std::string WhyNoUpgrade(CvUnit* pUnit)
	{
		const UnitTypes eUpgrade = pUnit->GetUpgradeUnitType();
		if (eUpgrade == NO_UNIT || !pUnit->CanUpgradeTo(eUpgrade, true, NULL) || pUnit->CanUpgradeRightNow(false))
			return "";
		if (!pUnit->canMove())
			return "The unit has no moves left this turn";
		CvString szReason;
		pUnit->CanUpgradeTo(eUpgrade, false, &szReason);
		return Str(szReason.c_str());
	}

	std::string UnitActions(int iUnit)
	{
		std::string body;
		CvUnit* pUnit = MyUnit(iUnit, body);
		if (!pUnit)
			return body;

		const std::vector<Action> actions = Actions(pUnit);
		Json json;
		json.Int("unit_id", iUnit);
		json.Text("unit_name", Str(pUnit->getName().c_str()));
		const std::string szNoUpgrade = WhyNoUpgrade(pUnit);
		if (!szNoUpgrade.empty())
		{
			json.Text("upgrade_to", UnitName(pUnit->GetUpgradeUnitType()));
			json.Int("upgrade_cost", pUnit->upgradePrice(pUnit->GetUpgradeUnitType()));
			json.Text("upgrade_blocked", szNoUpgrade);
		}
		json.Key("actions").Open('[');
		for (size_t i = 0; i < actions.size(); i++)
		{
			const Action& action = actions[i];
			json.Open('{');
			json.Text("action", action.id);
			json.Text("name", action.name);
			if (!action.help.empty())
				json.Text("help", action.help);
			if (!action.note.empty())
				json.Text("note", action.note);
			if (action.bAnyTarget)
				json.Bool("needs_target", true);
			if (!action.targets.empty())
			{
				json.Bool("needs_target", true);
				json.Key("targets").Open('[');
				for (size_t j = 0; j < action.targets.size(); j++)
				{
					const Target& target = action.targets[j];
					json.Open('{');
					json.Int("x", target.iX);
					json.Int("y", target.iY);
					if (target.iConnection >= 0)
						json.Int("connection", target.iConnection);
					if (!target.label.empty())
						json.Text("name", target.label);
					if (!target.yields.empty())
						json.Raw("yields", target.yields);
					json.Close('}');
				}
				json.Close(']');
			}
			json.Close('}');
		}
		json.Close(']');
		return Fields(json);
	}

	std::string UnitAction(const PipeViews::Request& request)
	{
		std::string body;
		CvUnit* pUnit = MyUnit(request.iUnit, body);
		if (!pUnit)
			return body;

		const std::vector<Action> actions = Actions(pUnit);
		for (size_t i = 0; i < actions.size(); i++)
		{
			const Action& action = actions[i];
			if (action.id != request.action)
				continue;
			if (action.eCommand != NO_COMMAND)
			{
				pUnit->doCommand(action.eCommand, action.iData, -1);
				return Success();
			}

			int iData1 = action.iData;
			int iData2 = -1;
			if (action.bAnyTarget)
			{
				CvPlot* pTarget = GC.getMap().plot(request.iX, request.iY);
				if (!pTarget || !pTarget->isRevealed(MyTeam()) || pTarget == pUnit->plot())
					return Refuse("INVALID_TARGET", "This action needs x and y of another tile that you have explored");
				iData1 = request.iX;
				iData2 = request.iY;
			}
			else if (!action.targets.empty())
			{
				const Target* pTarget = NULL;
				for (size_t j = 0; j < action.targets.size() && !pTarget; j++)
				{
					const Target& target = action.targets[j];
					if (target.iX == request.iX && target.iY == request.iY && (request.iConnection < 0 || request.iConnection == target.iConnection))
						pTarget = &target;
				}
				if (!pTarget)
					return Refuse("INVALID_TARGET", "x and y must be one of the targets that get_unit_actions lists for this action");
				iData1 = pTarget->iData1;
				iData2 = pTarget->iData2;
			}
			// Do not touch pUnit after this: many of these actions use the unit up
			pUnit->PushMission(action.eMission, iData1, iData2, 0, false, true);
			return Success();
		}
		if (request.action == "COMMAND_UPGRADE")
		{
			const std::string szNoUpgrade = WhyNoUpgrade(pUnit);
			if (!szNoUpgrade.empty())
				return Refuse("CANNOT_DO_ACTION", szNoUpgrade);
		}
		return Refuse("CANNOT_DO_ACTION", "The unit cannot do this now. get_unit_actions lists what it can do.");
	}

	// --- Settle sites -----------------------------------------------------------

	struct Site
	{
		int iValue;
		CvPlot* pPlot;
		bool operator<(const Site& other) const { return iValue > other.iValue; }
	};

	std::string SettleSites(int iLimit)
	{
		CvPlayer& kPlayer = GET_PLAYER(Me());
		std::vector<Site> sites;
		for (int i = 0; i < GC.getMap().numPlots(); i++)
		{
			CvPlot* pPlot = GC.getMap().plotByIndexUnchecked(i);
			if (!pPlot->isRevealed(MyTeam()) || !kPlayer.canFoundCityExt(pPlot->getX(), pPlot->getY(), false, true))
				continue;
			Site site;
			site.pPlot = pPlot;
			site.iValue = kPlayer.getPlotFoundValue(pPlot->getX(), pPlot->getY());
			if (site.iValue > 0)
				sites.push_back(site);
		}
		std::stable_sort(sites.begin(), sites.end());

		Json json;
		json.Int("total", static_cast<int>(sites.size()));
		json.Key("sites").Open('[');
		for (size_t i = 0; i < sites.size() && (iLimit < 0 || static_cast<int>(i) < iLimit); i++)
		{
			CvPlot* pPlot = sites[i].pPlot;
			json.Open('{');
			json.Int("x", pPlot->getX());
			json.Int("y", pPlot->getY());
			json.Int("value", sites[i].iValue);
			json.Bool("is_coastal", pPlot->isCoastalLand());
			json.Bool("is_river", pPlot->isRiver());
			json.Bool("is_fresh_water", pPlot->isFreshWater());
			json.Close('}');
		}
		json.Close(']');
		return Fields(json);
	}

	// --- Cities -----------------------------------------------------------------

	const struct { CityAIFocusTypes eFocus; const char* szName; } FOCUS[] =
	{
		{ NO_CITY_AI_FOCUS_TYPE, "default" }, { CITY_AI_FOCUS_TYPE_FOOD, "food" },
		{ CITY_AI_FOCUS_TYPE_PRODUCTION, "production" }, { CITY_AI_FOCUS_TYPE_GOLD, "gold" },
		{ CITY_AI_FOCUS_TYPE_SCIENCE, "science" }, { CITY_AI_FOCUS_TYPE_CULTURE, "culture" },
		{ CITY_AI_FOCUS_TYPE_GREAT_PEOPLE, "great_people" }, { CITY_AI_FOCUS_TYPE_FAITH, "faith" },
	};
	const int NUM_FOCUS = sizeof(FOCUS) / sizeof(FOCUS[0]);

	void Offer(Json& json, CvCity* pCity, const std::vector<int>& buildings, UnitTypes eUnit, BuildingTypes eBuilding, YieldTypes eYield)
	{
		if (!pCity->IsCanPurchase(buildings, false, true, eUnit, eBuilding, NO_PROJECT, eYield))
			return;
		int iCost = 0;
		if (eUnit != NO_UNIT)
			iCost = eYield == YIELD_GOLD ? pCity->GetPurchaseCost(eUnit) : pCity->GetFaithPurchaseCost(eUnit, true);
		else
			iCost = eYield == YIELD_GOLD ? pCity->GetPurchaseCost(eBuilding) : pCity->GetFaithPurchaseCost(eBuilding);
		if (iCost <= 0)
			return;
		json.Open('{');
		if (eUnit != NO_UNIT)
		{
			json.Int("unit_type", eUnit);
			json.Text("name", UnitName(eUnit));
		}
		else
		{
			json.Int("building_type", eBuilding);
			json.Text("name", BuildingName(eBuilding));
		}
		json.Text("yield", eYield == YIELD_GOLD ? "gold" : "faith");
		json.Int("cost", iCost);
		json.Bool("can_buy_now", pCity->IsCanPurchase(buildings, true, true, eUnit, eBuilding, NO_PROJECT, eYield) && (eUnit == NO_UNIT || pCity->CanPlaceUnitHere(eUnit)));
		json.Close('}');
	}

	void Purchases(Json& json, CvCity* pCity)
	{
		// The same count that the slow version of IsCanPurchase makes for each item
		std::vector<int> buildings(GC.getNumBuildingInfos(), 0);
		const CvPlayer& kPlayer = GET_PLAYER(pCity->getOwner());
		int iLoop = 0;
		for (const CvCity* pLoopCity = kPlayer.firstCity(&iLoop); pLoopCity != NULL; pLoopCity = kPlayer.nextCity(&iLoop))
		{
			const std::vector<BuildingTypes>& here = pLoopCity->GetCityBuildings()->GetAllBuildingsHere();
			for (size_t i = 0; i < here.size(); i++)
				buildings[here[i]]++;
		}

		const YieldTypes aeYields[2] = { YIELD_GOLD, YIELD_FAITH };
		json.Key("purchases").Open('[');
		for (int iYield = 0; iYield < 2; iYield++)
		{
			for (int i = 0; i < GC.getNumUnitInfos(); i++)
			{
				if (GC.getUnitInfo(static_cast<UnitTypes>(i)))
					Offer(json, pCity, buildings, static_cast<UnitTypes>(i), NO_BUILDING, aeYields[iYield]);
			}
			for (int i = 0; i < GC.getNumBuildingInfos(); i++)
			{
				if (GC.getBuildingInfo(static_cast<BuildingTypes>(i)))
					Offer(json, pCity, buildings, NO_UNIT, static_cast<BuildingTypes>(i), aeYields[iYield]);
			}
		}
		json.Close(']');

		json.Key("tiles_for_sale").Open('[');
		for (int i = 0; i < pCity->GetNumWorkablePlots(); i++)
		{
			CvPlot* pPlot = pCity->GetCityCitizens()->GetCityPlotFromIndex(i);
			if (!pPlot || !pPlot->isRevealed(MyTeam()) || !pCity->CanBuyPlot(pPlot->getX(), pPlot->getY(), true))
				continue;
			json.Open('{');
			json.Int("x", pPlot->getX());
			json.Int("y", pPlot->getY());
			json.Int("cost", pCity->GetBuyPlotCost(pPlot->getX(), pPlot->getY()));
			json.Raw("yields", PipeViews::TileYields(pPlot));
			json.Close('}');
		}
		json.Close(']');
	}

	std::string CityDetail(int iCity)
	{
		CvCity* pCity = iCity >= 0 ? MyCity(iCity) : NULL;
		if (!pCity)
			return Refuse("INVALID_CITY", "You have no such city");

		CvCityCitizens* pCitizens = pCity->GetCityCitizens();
		CvCityBuildings* pBuildings = pCity->GetCityBuildings();
		Json json;
		json.Int("city_id", iCity);
		json.Text("name", Str(pCity->getName()));
		json.Int("x", pCity->getX());
		json.Int("y", pCity->getY());
		json.Int("population", pCity->getPopulation());
		json.Int("hit_points", pCity->GetMaxHitPoints() - pCity->getDamage());
		json.Int("max_hit_points", pCity->GetMaxHitPoints());
		json.Bool("is_puppet", pCity->IsPuppet());
		json.Int("resistance_turns", pCity->GetResistanceTurns());
		json.Bool("is_razing", pCity->IsRazing());
		json.Bool("is_blockaded", pCity->IsBlockadedWaterAndLand());

		json.Key("border_growth").Open('{');
		json.Int("culture_stored_times100", pCity->GetJONSCultureStoredTimes100());
		json.Int("culture_needed", pCity->GetJONSCultureThreshold());
		json.Int("culture_per_turn_times100", pCity->getYieldRateTimes100(YIELD_CULTURE, false));
		json.Close('}');

		for (int i = 0; i < NUM_FOCUS; i++)
		{
			if (FOCUS[i].eFocus == pCitizens->GetFocusType())
				json.Text("focus", FOCUS[i].szName);
		}

		json.Key("buildings").Open('[');
		for (int i = 0; i < GC.getNumBuildingInfos(); i++)
		{
			const BuildingTypes eBuilding = static_cast<BuildingTypes>(i);
			CvBuildingEntry* pInfo = GC.getBuildingInfo(eBuilding);
			if (!pInfo || pBuildings->GetNumBuilding(eBuilding) <= 0)
				continue;
			json.Open('{');
			json.Int("building_type", i);
			json.Text("name", BuildingName(eBuilding));
			const int iSlots = pInfo->GetSpecialistCount();
			if (iSlots > 0)
			{
				CvSpecialistInfo* pSpecialist = GC.getSpecialistInfo(static_cast<SpecialistTypes>(pInfo->GetSpecialistType()));
				json.Text("specialist", pSpecialist ? Str(pSpecialist->GetDescription()) : "");
				json.Int("specialists", pCitizens->GetNumSpecialistsInBuilding(eBuilding));
				json.Int("specialist_slots", iSlots);
			}
			json.Close('}');
		}
		json.Close(']');

		json.Key("worked_tiles").Open('[');
		for (int i = 0; i < pCity->GetNumWorkablePlots(); i++)
		{
			CvPlot* pPlot = pCitizens->GetCityPlotFromIndex(i);
			if (!pPlot || !pCitizens->IsWorkingPlot(i))
				continue;
			json.Open('{');
			json.Int("x", pPlot->getX());
			json.Int("y", pPlot->getY());
			json.Raw("yields", PipeViews::TileYields(pPlot));
			json.Close('}');
		}
		json.Close(']');

		json.Key("attack_targets").Open('[');
		if (pCity->CanRangeStrikeNow())
		{
			for (int i = 0; i < GC.getMap().numPlots(); i++)
			{
				CvPlot* pPlot = GC.getMap().plotByIndexUnchecked(i);
				if (!pPlot->isVisible(MyTeam()) || !pCity->canRangeStrikeAt(pPlot->getX(), pPlot->getY()))
					continue;
				json.Open('{');
				json.Int("x", pPlot->getX());
				json.Int("y", pPlot->getY());
				json.Close('}');
			}
		}
		json.Close(']');

		Purchases(json, pCity);
		return Fields(json);
	}

	std::string CityPurchase(const PipeViews::Request& request)
	{
		CvCity* pCity = request.iCity >= 0 ? MyCity(request.iCity) : NULL;
		if (!pCity)
			return Refuse("INVALID_CITY", "You have no such city");
		if (request.yield != "gold" && request.yield != "faith")
			return Refuse("INVALID_ARGUMENT", "yield must be gold or faith");
		const YieldTypes eYield = request.yield == "gold" ? YIELD_GOLD : YIELD_FAITH;
		const UnitTypes eUnit = static_cast<UnitTypes>(request.iUnitType);
		const BuildingTypes eBuilding = static_cast<BuildingTypes>(request.iBuildingType);
		const bool bUnit = eUnit >= 0 && eUnit < GC.getNumUnitInfos() && GC.getUnitInfo(eUnit);
		const bool bBuilding = eBuilding >= 0 && eBuilding < GC.getNumBuildingInfos() && GC.getBuildingInfo(eBuilding);
		if (bUnit == bBuilding)
			return Refuse("INVALID_ARGUMENT", "Give either a valid unit_type or a valid building_type");

		const char* const szRefused = "The city cannot buy this now. get_city lists what it can buy.";
		if (bUnit)
		{
			if (!pCity->CanPlaceUnitHere(eUnit))
				return Refuse("CANNOT_PURCHASE", "Another unit of this kind stands in the city. Move it away first.");
			if (!pCity->IsCanPurchase(true, true, eUnit, NO_BUILDING, NO_PROJECT, eYield))
				return Refuse("CANNOT_PURCHASE", szRefused);
			pCity->PurchaseUnit(eUnit, eYield);
		}
		else
		{
			if (!pCity->IsCanPurchase(true, true, NO_UNIT, eBuilding, NO_PROJECT, eYield))
				return Refuse("CANNOT_PURCHASE", szRefused);
			pCity->PurchaseBuilding(eBuilding, eYield);
		}
		return Success();
	}

	std::string CityBuyTile(const PipeViews::Request& request)
	{
		CvCity* pCity = request.iCity >= 0 ? MyCity(request.iCity) : NULL;
		if (!pCity)
			return Refuse("INVALID_CITY", "You have no such city");
		if (!GC.getMap().plot(request.iX, request.iY) || !pCity->CanBuyPlot(request.iX, request.iY))
			return Refuse("CANNOT_PURCHASE", "The city cannot buy this tile now. get_city lists the tiles for sale.");
		pCity->BuyPlot(request.iX, request.iY);
		return Success();
	}

	std::string CityFocus(const PipeViews::Request& request)
	{
		CvCity* pCity = request.iCity >= 0 ? MyCity(request.iCity) : NULL;
		if (!pCity)
			return Refuse("INVALID_CITY", "You have no such city");
		if (pCity->IsPuppet())
			return Refuse("CANNOT_SET_FOCUS", "You do not control what a puppet works on");
		for (int i = 0; i < NUM_FOCUS; i++)
		{
			if (request.action == FOCUS[i].szName)
			{
				pCity->GetCityCitizens()->SetFocusType(FOCUS[i].eFocus, true);
				return Success();
			}
		}
		return Refuse("INVALID_ARGUMENT", "No such focus");
	}

	std::string CityAttack(const PipeViews::Request& request)
	{
		CvCity* pCity = request.iCity >= 0 ? MyCity(request.iCity) : NULL;
		if (!pCity)
			return Refuse("INVALID_CITY", "You have no such city");
		if (!pCity->CanRangeStrikeNow() || !GC.getMap().plot(request.iX, request.iY) || !pCity->canRangeStrikeAt(request.iX, request.iY))
			return Refuse("CANNOT_ATTACK", "The city cannot attack this tile now. get_city lists its targets.");
		if (pCity->doTask(TASK_RANGED_ATTACK, request.iX, request.iY) == TASK_ABORTED)
			return Refuse("CANNOT_ATTACK", "The game did not carry the attack out");
		return Success();
	}

	// --- Diplomacy --------------------------------------------------------------

	const struct { MinorCivQuestTypes eQuest; const char* szName; } QUESTS[] =
	{
		{ MINOR_CIV_QUEST_ROUTE, "connect it to your capital with a road" },
		{ MINOR_CIV_QUEST_KILL_CAMP, "destroy a barbarian camp" },
		{ MINOR_CIV_QUEST_CONNECT_RESOURCE, "connect a resource" },
		{ MINOR_CIV_QUEST_CONSTRUCT_WONDER, "build a wonder" },
		{ MINOR_CIV_QUEST_GREAT_PERSON, "get a great person" },
		{ MINOR_CIV_QUEST_KILL_CITY_STATE, "conquer a city-state" },
		{ MINOR_CIV_QUEST_FIND_PLAYER, "find a civilization" },
		{ MINOR_CIV_QUEST_FIND_NATURAL_WONDER, "find a natural wonder" },
		{ MINOR_CIV_QUEST_GIVE_GOLD, "give it gold, because someone bullied it" },
		{ MINOR_CIV_QUEST_PLEDGE_TO_PROTECT, "pledge to protect it" },
		{ MINOR_CIV_QUEST_CONTEST_CULTURE, "gain the most culture" },
		{ MINOR_CIV_QUEST_CONTEST_FAITH, "gain the most faith" },
		{ MINOR_CIV_QUEST_CONTEST_TECHS, "learn the most technologies" },
		{ MINOR_CIV_QUEST_INVEST, "invest in it: gifts of gold count for more" },
		{ MINOR_CIV_QUEST_BULLY_CITY_STATE, "demand tribute from a city-state" },
		{ MINOR_CIV_QUEST_DENOUNCE_MAJOR, "denounce a civilization" },
		{ MINOR_CIV_QUEST_SPREAD_RELIGION, "spread a religion to it" },
		{ MINOR_CIV_QUEST_TRADE_ROUTE, "send it a trade route" },
		{ MINOR_CIV_QUEST_FIND_CITY, "find a city" },
		{ MINOR_CIV_QUEST_WAR, "go to war with a civilization" },
		{ MINOR_CIV_QUEST_CONSTRUCT_NATIONAL_WONDER, "build a national wonder" },
		{ MINOR_CIV_QUEST_FIND_CITY_STATE, "find a city-state" },
	};

	// What a quest is about, where the quest data says so
	std::string QuestTarget(MinorCivQuestTypes eQuest, int iData)
	{
		if (iData < 0)
			return "";
		switch (eQuest)
		{
		case MINOR_CIV_QUEST_CONNECT_RESOURCE:
		{
			CvResourceInfo* pInfo = iData < GC.getNumResourceInfos() ? GC.getResourceInfo(static_cast<ResourceTypes>(iData)) : NULL;
			return pInfo ? Str(pInfo->GetDescription()) : "";
		}
		case MINOR_CIV_QUEST_CONSTRUCT_WONDER:
		case MINOR_CIV_QUEST_CONSTRUCT_NATIONAL_WONDER:
			return iData < GC.getNumBuildingInfos() ? BuildingName(static_cast<BuildingTypes>(iData)) : "";
		case MINOR_CIV_QUEST_GREAT_PERSON:
			return iData < GC.getNumUnitInfos() ? UnitName(static_cast<UnitTypes>(iData)) : "";
		case MINOR_CIV_QUEST_SPREAD_RELIGION:
		{
			CvReligionEntry* pInfo = iData < GC.getNumReligionInfos() ? GC.getReligionInfo(static_cast<ReligionTypes>(iData)) : NULL;
			return pInfo ? Str(pInfo->GetDescription()) : "";
		}
		case MINOR_CIV_QUEST_KILL_CITY_STATE:
		case MINOR_CIV_QUEST_FIND_PLAYER:
		case MINOR_CIV_QUEST_GIVE_GOLD:
		case MINOR_CIV_QUEST_PLEDGE_TO_PROTECT:
		case MINOR_CIV_QUEST_BULLY_CITY_STATE:
		case MINOR_CIV_QUEST_DENOUNCE_MAJOR:
		case MINOR_CIV_QUEST_WAR:
			// The game names these civs in the quest, met or not
			return iData < MAX_CIV_PLAYERS ? Str(GET_PLAYER(static_cast<PlayerTypes>(iData)).getCivilizationShortDescription()) : "";
		default:
			return "";
		}
	}

	void Quests(Json& json, CvMinorCivAI* pMinor)
	{
		json.Key("quests").Open('[');
		for (int i = 0; i < NUM_MINOR_CIV_QUEST_TYPES; i++)
		{
			const MinorCivQuestTypes eQuest = static_cast<MinorCivQuestTypes>(i);
			if (!pMinor->IsActiveQuestForPlayer(Me(), eQuest) || !pMinor->IsDisplayedQuestForPlayer(Me(), eQuest))
				continue;
			const int iData1 = pMinor->GetQuestData1(Me(), eQuest);
			const int iData2 = pMinor->GetQuestData2(Me(), eQuest);
			const char* szName = "a special quest (see its notification)";
			for (size_t j = 0; j < sizeof(QUESTS) / sizeof(QUESTS[0]); j++)
			{
				if (QUESTS[j].eQuest == eQuest)
					szName = QUESTS[j].szName;
			}
			json.Open('{');
			json.Int("quest_type", i);
			json.Text("name", szName);
			const std::string target = QuestTarget(eQuest, iData1);
			if (!target.empty())
				json.Text("target", target);
			if (eQuest == MINOR_CIV_QUEST_KILL_CAMP)
			{
				json.Int("x", iData1);
				json.Int("y", iData2);
			}
			if (eQuest == MINOR_CIV_QUEST_CONTEST_CULTURE || eQuest == MINOR_CIV_QUEST_CONTEST_FAITH || eQuest == MINOR_CIV_QUEST_CONTEST_TECHS)
			{
				json.Int("your_score", pMinor->GetContestValueForPlayer(Me(), eQuest));
				json.Int("leader_score", pMinor->GetContestValueForLeader(eQuest));
			}
			const int iTurns = pMinor->GetQuestTurnsRemaining(Me(), eQuest, GC.getGame().getGameTurn());
			if (iTurns >= 0)
				json.Int("turns_left", iTurns);
			json.Close('}');
		}
		json.Close(']');
	}

	const char* const MINOR_GIFTS[3] = { "gift_small", "gift_medium", "gift_large" };

	int MinorGift(int iSize)
	{
		switch (iSize)
		{
		case 0:
			return GD_INT_GET(MINOR_GOLD_GIFT_SMALL);
		case 1:
			return GD_INT_GET(MINOR_GOLD_GIFT_MEDIUM);
		default:
			return GD_INT_GET(MINOR_GOLD_GIFT_LARGE);
		}
	}

	// What the city-state popup lets the player do now, with a note for each
	std::vector<std::pair<std::string, std::string> > MinorActions(PlayerTypes eMinor)
	{
		std::vector<std::pair<std::string, std::string> > actions;
		CvPlayer& kMe = GET_PLAYER(Me());
		CvPlayer& kMinor = GET_PLAYER(eMinor);
		CvMinorCivAI* pMinor = kMinor.GetMinorCivAI();

		if (GET_TEAM(MyTeam()).isAtWar(kMinor.getTeam()))
		{
			if (!pMinor->IsPeaceBlocked(MyTeam()))
				actions.push_back(std::make_pair(std::string("make_peace"), std::string("The war ends at once.")));
			return actions;
		}
		for (int i = 0; i < 3; i++)
		{
			if (GD_INT_GET(CSD_GOLD_GIFT_DISABLED) || kMe.GetTreasury()->GetGold() < MinorGift(i))
				continue;
			std::ostringstream os;
			os << MinorGift(i) << " gold for " << pMinor->GetFriendshipFromGoldGift(Me(), MinorGift(i)) << " influence.";
			actions.push_back(std::make_pair(std::string(MINOR_GIFTS[i]), os.str()));
		}
		if (pMinor->CanMajorProtect(Me(), false))
			actions.push_back(std::make_pair(std::string("pledge_protection"), std::string("")));
		if (pMinor->CanMajorWithdrawProtection(Me()))
			actions.push_back(std::make_pair(std::string("end_protection"), std::string("")));
		if (pMinor->CanMajorBullyGold(Me()))
		{
			std::ostringstream os;
			os << "Demand " << pMinor->GetBullyGoldAmount(Me()) << " gold as tribute. Costs influence.";
			actions.push_back(std::make_pair(std::string("demand_gold"), os.str()));
		}
		if (pMinor->CanMajorBullyUnit(Me()))
		{
			const UnitTypes eUnit = kMe.GetSpecificUnitType(pMinor->GetBullyUnit());
			if (eUnit != NO_UNIT)
				actions.push_back(std::make_pair(std::string("demand_unit"), "Demand a " + UnitName(eUnit) + " as tribute. Costs influence."));
		}
		return actions;
	}

	std::string Diplomacy()
	{
		CvPlayerAI& kMe = GET_PLAYER(Me());
		CvTeam& kMyTeam = GET_TEAM(MyTeam());
		CvDiplomacyAI* pMyDiplomacy = kMe.GetDiplomacyAI();
		static const char* const APPROACHES[NUM_CIV_APPROACHES] = { "war", "hostile", "deceptive", "guarded", "afraid", "neutral", "friendly" };
		static const char* const PERSONALITIES[NUM_MINOR_CIV_PERSONALITY_TYPES] = { "friendly", "neutral", "hostile", "irrational" };
		static const char* const TRAITS[NUM_MINOR_CIV_TRAIT_TYPES] = { "cultured", "militaristic", "maritime", "mercantile", "religious" };

		Json json;
		json.Int("your_score", kMe.GetScore());
		json.Key("civilizations").Open('[');
		int iUnmet = 0;
		for (int i = 0; i < MAX_MAJOR_CIVS; i++)
		{
			const PlayerTypes ePlayer = static_cast<PlayerTypes>(i);
			CvPlayerAI& kPlayer = GET_PLAYER(ePlayer);
			if (!kPlayer.isAlive() || kPlayer.getTeam() == MyTeam())
				continue;
			if (!Knows(ePlayer))
			{
				iUnmet++;
				continue;
			}
			CvTeam& kTeam = GET_TEAM(kPlayer.getTeam());
			json.Open('{');
			json.Int("player_id", i);
			json.Text("civilization", Str(kPlayer.getCivilizationShortDescription()));
			json.Text("leader", Str(kPlayer.getName()));
			json.Int("score", kPlayer.GetScore());
			CvEraInfo* pEra = GC.getEraInfo(kPlayer.GetCurrentEra());
			json.Text("era", pEra ? Str(pEra->GetDescription()) : "");
			json.Bool("at_war", kMyTeam.isAtWar(kPlayer.getTeam()));
			json.Bool("can_declare_war", kMyTeam.canDeclareWar(kPlayer.getTeam(), Me()));
			const CivApproachTypes eApproach = pMyDiplomacy->GetVisibleApproachTowardsUs(ePlayer);
			if (!kPlayer.isHuman() && eApproach >= 0 && eApproach < NUM_CIV_APPROACHES)
				json.Text("attitude", APPROACHES[eApproach]);
			json.Bool("declared_friendship", pMyDiplomacy->IsDoFAccepted(ePlayer));
			json.Bool("you_denounced_them", pMyDiplomacy->IsDenouncedPlayer(ePlayer));
			json.Bool("they_denounced_you", kPlayer.GetDiplomacyAI()->IsDenouncedPlayer(Me()));
			json.Bool("their_borders_open_to_you", kTeam.IsAllowsOpenBordersToTeam(MyTeam()));
			json.Bool("your_borders_open_to_them", kMyTeam.IsAllowsOpenBordersToTeam(kPlayer.getTeam()));
			json.Bool("defensive_pact", kMyTeam.IsHasDefensivePact(kPlayer.getTeam()));
			json.Bool("research_agreement", kMyTeam.IsHasResearchAgreement(kPlayer.getTeam()));
			json.Fields(PipeDiplomacy::Topics(ePlayer));
			json.Close('}');
		}
		json.Close(']');
		json.Int("unmet_civilizations", iUnmet);

		json.Key("city_states").Open('[');
		for (int i = MAX_MAJOR_CIVS; i < MAX_CIV_PLAYERS; i++)
		{
			const PlayerTypes ePlayer = static_cast<PlayerTypes>(i);
			CvPlayerAI& kPlayer = GET_PLAYER(ePlayer);
			if (!kPlayer.isAlive() || !kPlayer.isMinorCiv() || !Knows(ePlayer))
				continue;
			CvMinorCivAI* pMinor = kPlayer.GetMinorCivAI();
			json.Open('{');
			json.Int("player_id", i);
			json.Text("name", Str(kPlayer.getCivilizationShortDescription()));
			if (pMinor->GetPersonality() >= 0 && pMinor->GetPersonality() < NUM_MINOR_CIV_PERSONALITY_TYPES)
				json.Text("personality", PERSONALITIES[pMinor->GetPersonality()]);
			if (pMinor->GetTrait() >= 0 && pMinor->GetTrait() < NUM_MINOR_CIV_TRAIT_TYPES)
				json.Text("trait", TRAITS[pMinor->GetTrait()]);
			json.Bool("at_war", kMyTeam.isAtWar(kPlayer.getTeam()));
			json.Int("influence", pMinor->GetEffectiveFriendshipWithMajor(Me()));
			json.Bool("is_friend", pMinor->IsFriends(Me()));
			json.Bool("is_ally", pMinor->IsAllies(Me()));
			const PlayerTypes eAlly = pMinor->GetAlly();
			if (eAlly != NO_PLAYER && eAlly != Me())
			{
				json.Text("ally", PipeViews::PlayerName(eAlly));
				if (Knows(eAlly))
					json.Int("ally_influence", pMinor->GetEffectiveFriendshipWithMajor(eAlly));
			}
			json.Bool("you_protect_it", pMinor->IsProtectedByMajor(Me()));
			Quests(json, pMinor);
			const std::vector<std::pair<std::string, std::string> > actions = MinorActions(ePlayer);
			json.Key("actions").Open('[');
			for (size_t j = 0; j < actions.size(); j++)
			{
				json.Open('{');
				json.Text("action", actions[j].first);
				if (!actions[j].second.empty())
					json.Text("note", actions[j].second);
				json.Close('}');
			}
			json.Close(']');
			json.Close('}');
		}
		json.Close(']');
		return Fields(json);
	}

	// Same calls as CvDllNetMessageHandler, which answers the game's own popup
	std::string CityStateAction(const PipeViews::Request& request)
	{
		const PlayerTypes eMinor = static_cast<PlayerTypes>(request.iPlayer);
		if (eMinor < MAX_MAJOR_CIVS || eMinor >= MAX_CIV_PLAYERS || !GET_PLAYER(eMinor).isAlive() || !GET_PLAYER(eMinor).isMinorCiv() || !Knows(eMinor))
			return Refuse("INVALID_PLAYER_ID", "player_id must be a city-state that you have met");

		const std::vector<std::pair<std::string, std::string> > actions = MinorActions(eMinor);
		bool bListed = false;
		for (size_t i = 0; i < actions.size(); i++)
			bListed = bListed || actions[i].first == request.action;
		if (!bListed)
			return Refuse("CANNOT_DO_ACTION", "This is not possible now. get_diplomacy lists what you can do with each city-state.");

		CvMinorCivAI* pMinor = GET_PLAYER(eMinor).GetMinorCivAI();
		for (int i = 0; i < 3; i++)
		{
			if (request.action == MINOR_GIFTS[i])
				pMinor->DoGoldGiftFromMajor(Me(), MinorGift(i));
		}
		if (request.action == "make_peace")
			GET_TEAM(MyTeam()).makePeace(GET_PLAYER(eMinor).getTeam(), true, false, Me());
		else if (request.action == "pledge_protection")
			pMinor->DoChangeProtectionFromMajor(Me(), true, false, true);
		else if (request.action == "end_protection")
			pMinor->DoChangeProtectionFromMajor(Me(), false, false, true);
		else if (request.action == "demand_gold")
			pMinor->DoMajorBullyGold(Me(), pMinor->GetBullyGoldAmount(Me()));
		else if (request.action == "demand_unit")
			pMinor->DoMajorBullyUnit(Me(), GET_PLAYER(Me()).GetSpecificUnitType(pMinor->GetBullyUnit()));

		return Success() + ",\"influence\":" + FSerialization::toString(pMinor->GetEffectiveFriendshipWithMajor(Me()));
	}

	// --- Resources --------------------------------------------------------------

	std::string Resources()
	{
		const CvPlayer& kMe = GET_PLAYER(Me());
		static const char* const USAGES[NUM_RESOURCEUSAGE_TYPES] = { "bonus", "strategic", "luxury" };
		Json json;
		json.Key("resources").Open('[');
		for (int i = 0; i < GC.getNumResourceInfos(); i++)
		{
			const ResourceTypes eResource = static_cast<ResourceTypes>(i);
			CvResourceInfo* pInfo = GC.getResourceInfo(eResource);
			if (!pInfo || pInfo->getResourceUsage() == RESOURCEUSAGE_BONUS)
				continue;
			const int iTotal = kMe.getNumResourceTotal(eResource, true);
			const int iUsed = kMe.getNumResourceUsed(eResource);
			if (iTotal == 0 && iUsed == 0 && kMe.getResourceExport(eResource) == 0)
				continue;
			json.Open('{');
			json.Int("resource_type", i);
			json.Text("name", Str(pInfo->GetDescription()));
			json.Text("usage", USAGES[pInfo->getResourceUsage()]);
			json.Int("total", iTotal);
			json.Int("used", iUsed);
			json.Int("available", kMe.getNumResourceAvailable(eResource, true));
			json.Int("imported", kMe.getResourceImportFromMajor(eResource));
			json.Int("from_city_states", kMe.getResourceFromMinors(eResource));
			json.Int("exported", kMe.getResourceExport(eResource));
			json.Close('}');
		}
		json.Close(']');
		return Fields(json);
	}

	// --- Victory ----------------------------------------------------------------

	void Conquest(Json& json)
	{
		json.Key("original_capitals").Open('[');
		for (int i = 0; i < MAX_MAJOR_CIVS; i++)
		{
			CvPlayer& kHolder = GET_PLAYER(static_cast<PlayerTypes>(i));
			if (!kHolder.isAlive() || !Knows(static_cast<PlayerTypes>(i)))
				continue;
			int iLoop = 0;
			for (CvCity* pCity = kHolder.firstCity(&iLoop); pCity != NULL; pCity = kHolder.nextCity(&iLoop))
			{
				if (!pCity->IsOriginalMajorCapital() || (kHolder.getTeam() != MyTeam() && !pCity->isRevealed(MyTeam(), false, false)))
					continue;
				json.Open('{');
				json.Text("city", Str(pCity->getName()));
				json.Text("original_owner", PipeViews::PlayerName(pCity->getOriginalOwner()));
				json.Text("held_by", PipeViews::PlayerName(pCity->getOwner()));
				json.Close('}');
			}
		}
		json.Close(']');
	}

	void Culture(Json& json)
	{
		static const char* const LEVELS[] = { "unknown", "exotic", "familiar", "popular", "influential", "dominant" };
		CvPlayerCulture* pCulture = GET_PLAYER(Me()).GetCulture();
		json.Int("tourism_per_turn_times100", pCulture->GetTourism());
		json.Int("influential_civilizations", pCulture->GetNumCivsInfluentialOn());
		json.Int("influential_needed", GC.getGame().GetGameCulture()->GetNumCivsInfluentialForWin());
		json.Key("influence").Open('[');
		for (int i = 0; i < MAX_MAJOR_CIVS; i++)
		{
			const PlayerTypes ePlayer = static_cast<PlayerTypes>(i);
			if (!GET_PLAYER(ePlayer).isAlive() || GET_PLAYER(ePlayer).getTeam() == MyTeam() || !Knows(ePlayer))
				continue;
			const InfluenceLevelTypes eLevel = pCulture->GetInfluenceLevel(ePlayer);
			const long long iLifetime = GET_PLAYER(ePlayer).GetJONSCultureEverGeneratedTimes100();
			json.Open('{');
			json.Text("civilization", PipeViews::PlayerName(ePlayer));
			if (eLevel >= 0 && eLevel < static_cast<int>(sizeof(LEVELS) / sizeof(LEVELS[0])))
				json.Text("level", LEVELS[eLevel]);
			json.Int("percent", iLifetime > 0 ? static_cast<int>(100LL * pCulture->GetInfluenceOnTimes100(ePlayer) / iLifetime) : 0);
			json.Int("per_turn_times100", pCulture->GetInfluencePerTurnTimes100(ePlayer));
			json.Close('}');
		}
		json.Close(']');
	}

	void Spaceship(Json& json, VictoryTypes eVictory)
	{
		json.Key("projects").Open('[');
		for (int i = 0; i < GC.getNumProjectInfos(); i++)
		{
			const ProjectTypes eProject = static_cast<ProjectTypes>(i);
			CvProjectEntry* pInfo = GC.getProjectInfo(eProject);
			if (!pInfo || pInfo->GetVictoryThreshold(eVictory) <= 0)
				continue;
			json.Open('{');
			json.Text("name", Str(pInfo->GetDescription()));
			json.Int("needed", pInfo->GetVictoryThreshold(eVictory));
			json.Int("done", GET_TEAM(MyTeam()).getProjectCount(eProject));
			json.Text("technology", TechName(pInfo->GetTechPrereq()));
			json.Key("others").Open('[');
			for (int j = 0; j < MAX_MAJOR_CIVS; j++)
			{
				const PlayerTypes ePlayer = static_cast<PlayerTypes>(j);
				const TeamTypes eTeam = GET_PLAYER(ePlayer).getTeam();
				if (!GET_PLAYER(ePlayer).isAlive() || eTeam == MyTeam() || !Knows(ePlayer) || GET_TEAM(eTeam).getProjectCount(eProject) <= 0)
					continue;
				json.Open('{');
				json.Text("civilization", PipeViews::PlayerName(ePlayer));
				json.Int("done", GET_TEAM(eTeam).getProjectCount(eProject));
				json.Close('}');
			}
			json.Close(']');
			json.Close('}');
		}
		json.Close(']');
	}

	std::string VictoryProgress()
	{
		CvGame& kGame = GC.getGame();
		Json json;
		json.Int("max_turns", kGame.getMaxTurns());
		json.Int("your_score", GET_PLAYER(Me()).GetScore());
		json.Key("victories").Open('[');
		for (int i = 0; i < GC.getNumVictoryInfos(); i++)
		{
			const VictoryTypes eVictory = static_cast<VictoryTypes>(i);
			CvVictoryInfo* pInfo = GC.getVictoryInfo(eVictory);
			if (!pInfo || !kGame.isVictoryValid(eVictory))
				continue;
			json.Open('{');
			json.Text("victory", Str(pInfo->GetType()));
			json.Text("name", Str(pInfo->GetDescription()));
			if (pInfo->isConquest())
				Conquest(json);
			else if (pInfo->isInfluential())
				Culture(json);
			else if (pInfo->isDiploVote())
			{
				CvLeague* pLeague = kGame.GetGameLeagues()->GetActiveLeague();
				json.Bool("congress_exists", pLeague != NULL);
				json.Bool("united_nations", pLeague != NULL && pLeague->IsUnitedNations());
				json.Int("votes_needed", kGame.GetVotesNeededForDiploVictory());
				if (pLeague)
					json.Int("your_votes", pLeague->CalculateStartingVotesForMember(Me()));
			}
			else if (!pInfo->isEndScore() && !pInfo->isTargetScore())
				Spaceship(json, eVictory);
			json.Close('}');
		}
		json.Close(']');
		return Fields(json);
	}

	// --- Technologies -----------------------------------------------------------

	std::string TechTree()
	{
		CvPlayer& kMe = GET_PLAYER(Me());
		const CvTeamTechs* pKnown = GET_TEAM(MyTeam()).GetTeamTechs();

		// What each technology unlocks for this civilization
		std::vector<std::vector<std::string> > unlocks(GC.getNumTechInfos());
		for (int i = 0; i < GC.getNumUnitClassInfos(); i++)
		{
			const UnitTypes eUnit = kMe.GetSpecificUnitType(static_cast<UnitClassTypes>(i));
			CvUnitEntry* pInfo = eUnit != NO_UNIT ? GC.getUnitInfo(eUnit) : NULL;
			if (pInfo && pInfo->GetPrereqAndTech() >= 0)
				unlocks[pInfo->GetPrereqAndTech()].push_back(UnitName(eUnit));
		}
		for (int i = 0; i < GC.getNumBuildingClassInfos(); i++)
		{
			const BuildingTypes eBuilding = static_cast<BuildingTypes>(kMe.getCivilizationInfo().getCivilizationBuildings(i));
			CvBuildingEntry* pInfo = eBuilding != NO_BUILDING ? GC.getBuildingInfo(eBuilding) : NULL;
			if (pInfo && pInfo->GetPrereqAndTech() >= 0)
				unlocks[pInfo->GetPrereqAndTech()].push_back(BuildingName(eBuilding));
		}
		for (int i = 0; i < GC.getNumBuildInfos(); i++)
		{
			CvBuildInfo* pInfo = GC.getBuildInfo(static_cast<BuildTypes>(i));
			if (pInfo && pInfo->getTechPrereq() >= 0)
				unlocks[pInfo->getTechPrereq()].push_back(Str(pInfo->GetDescription()));
		}
		for (int i = 0; i < GC.getNumResourceInfos(); i++)
		{
			CvResourceInfo* pInfo = GC.getResourceInfo(static_cast<ResourceTypes>(i));
			if (pInfo && pInfo->getTechReveal() >= 0)
				unlocks[pInfo->getTechReveal()].push_back("reveals " + Str(pInfo->GetDescription()));
		}

		Json json;
		json.Key("techs").Open('[');
		for (int i = 0; i < GC.getNumTechInfos(); i++)
		{
			const TechTypes eTech = static_cast<TechTypes>(i);
			CvTechEntry* pInfo = GC.getTechInfo(eTech);
			if (!pInfo || pInfo->IsDisable())
				continue;
			CvEraInfo* pEra = GC.getEraInfo(static_cast<EraTypes>(pInfo->GetEra()));
			json.Open('{');
			json.Int("tech_id", i);
			json.Text("name", TechName(i));
			json.Text("era", pEra ? Str(pEra->GetDescription()) : "");
			json.Int("cost", kMe.GetPlayerTechs()->GetResearchCost(eTech));
			json.Bool("known", pKnown->HasTech(eTech));
			json.Bool("can_research", kMe.GetPlayerTechs()->CanResearch(eTech));
			json.Key("requires").Open('[');
			for (int j = 0; j < /*6*/ GD_INT_GET(NUM_AND_TECH_PREREQS); j++)
			{
				if (pInfo->GetPrereqAndTechs(j) >= 0)
					json.Text(TechName(pInfo->GetPrereqAndTechs(j)));
			}
			json.Close(']');
			json.Key("unlocks").Open('[');
			for (size_t j = 0; j < unlocks[i].size(); j++)
				json.Text(unlocks[i][j]);
			json.Close(']');
			json.Close('}');
		}
		json.Close(']');
		return Fields(json);
	}
}

std::string PipeViews::PlayerName(PlayerTypes ePlayer)
{
	if (ePlayer == NO_PLAYER)
		return "";
	if (!Knows(ePlayer))
		return "an unmet player";
	return Str(GET_PLAYER(ePlayer).getCivilizationShortDescription());
}

std::string PipeViews::TileYields(CvPlot* pPlot)
{
	Json json;
	json.Open('{');
	for (int i = 0; i < NUM_YIELDS; i++)
	{
		const int iYield = pPlot->calculateYield(YIELDS[i].eYield, true);
		if (iYield != 0)
			json.Int(YIELDS[i].szName, iYield);
	}
	json.Close('}');
	return json.Str();
}

std::string PipeViews::Help(const char* szHelpKey)
{
	const std::string help = Localized(szHelpKey);
	return help.empty() ? "" : ",\"help\":\"" + PipeJson::Escape(help) + "\"";
}

std::string PipeViews::UnitFacts(UnitTypes eUnit, CvCity* pCity)
{
	CvUnitEntry* pInfo = GC.getUnitInfo(eUnit);
	if (!pInfo)
		return "";
	Json json;
	json.Int("cost", pCity->getProductionNeeded(eUnit));
	json.Int("progress", pCity->getUnitProduction(eUnit));
	json.Int("moves", pInfo->GetMoves());
	if (pInfo->GetCombat() > 0)
		json.Int("strength", pInfo->GetCombat());
	if (pInfo->GetRangedCombat() > 0)
	{
		json.Int("ranged_strength", pInfo->GetRangedCombat());
		json.Int("range", pInfo->GetRange());
	}
	return Fields(json) + Help(pInfo->GetHelp());
}

std::string PipeViews::BuildingFacts(BuildingTypes eBuilding, CvCity* pCity)
{
	CvBuildingEntry* pInfo = GC.getBuildingInfo(eBuilding);
	if (!pInfo)
		return "";
	Json json;
	json.Int("cost", pCity->getProductionNeeded(eBuilding));
	json.Int("progress", pCity->GetCityBuildings()->GetBuildingProduction(eBuilding));
	json.Int("maintenance", pInfo->GetGoldMaintenance());
	if (::isWorldWonderClass(pInfo->GetBuildingClassInfo()))
		json.Bool("is_world_wonder", true);
	if (pInfo->GetHappiness() + pInfo->GetUnmoddedHappiness() != 0)
		json.Int("happiness", pInfo->GetHappiness() + pInfo->GetUnmoddedHappiness());
	if (pInfo->GetSpecialistCount() > 0)
		json.Int("specialist_slots", pInfo->GetSpecialistCount());
	json.Key("yields").Open('{');
	for (int i = 0; i < NUM_YIELDS; i++)
	{
		if (pInfo->GetYieldChange(YIELDS[i].eYield) != 0)
			json.Int(YIELDS[i].szName, pInfo->GetYieldChange(YIELDS[i].eYield));
	}
	json.Close('}');
	json.Key("yield_percent").Open('{');
	for (int i = 0; i < NUM_YIELDS; i++)
	{
		if (pInfo->GetYieldModifier(YIELDS[i].eYield) != 0)
			json.Int(YIELDS[i].szName, pInfo->GetYieldModifier(YIELDS[i].eYield));
	}
	json.Close('}');
	return Fields(json) + Help(pInfo->GetHelp());
}

std::string PipeViews::BuildFacts(BuildTypes eBuild, CvPlot* pPlot, CvUnit* pUnit)
{
	std::ostringstream os;
	const PlayerTypes eMe = pUnit->getOwner();
	// The plot counts only the units that stand on it.
	const int iTurns = pPlot->getBuildTurnsLeft(eBuild, eMe, 0, pUnit->plot() == pPlot ? 0 : pUnit->workRate(true));
	if (iTurns < INT_MAX)
		os << ",\"turns\":" << iTurns;

	const CvCity* pCity = pPlot->getEffectiveOwningCity();
	const CvReligion* pReligion = NULL;
	const CvBeliefEntry* pPantheon = NULL;
	if (pCity != NULL)
	{
		const ReligionTypes eReligion = pCity->GetCityReligions()->GetReligiousMajority();
		const BeliefTypes ePantheon = pCity->GetCityReligions()->GetSecondaryReligionPantheonBelief();
		if (eReligion != NO_RELIGION)
			pReligion = GC.getGame().GetGameReligions()->GetReligion(eReligion, pCity->getOwner());
		if (ePantheon != NO_BELIEF)
			pPantheon = GC.GetGameBeliefs()->GetEntry(ePantheon);
	}
	bool bFirst = true;
	for (int i = 0; i < NUM_YIELDS; i++)
	{
		const YieldTypes eYield = YIELDS[i].eYield;
		const int iChange = pPlot->getYieldWithBuild(eBuild, eYield, false, NUM_ROUTE_TYPES, eMe, pCity, pReligion, pPantheon)
			- pPlot->calculateYieldFast(eYield, false, pCity, pReligion, pPantheon);
		if (iChange == 0)
			continue;
		os << (bFirst ? ",\"yield_change\":{" : ",") << "\"" << YIELDS[i].szName << "\":" << iChange;
		bFirst = false;
	}
	if (!bFirst)
		os << "}";
	return os.str();
}

std::string PipeViews::UnitState(CvUnit* pUnit)
{
	Json json;
	json.Int("strength", pUnit->GetBaseCombatStrength());
	if (pUnit->GetAutomateType() == AUTOMATE_BUILD)
		json.Text("automated", "build");
	else if (pUnit->GetAutomateType() == AUTOMATE_EXPLORE)
		json.Text("automated", "explore");
	else if (pUnit->GetAutomateType() != NO_AUTOMATE)
		json.Text("automated", "other");
	if (pUnit->IsCanAttackRanged())
	{
		json.Int("ranged_strength", pUnit->GetBaseRangedCombatStrength());
		json.Int("range", pUnit->GetRange());
		json.Key("attack_targets").Open('[');
		const int iRange = pUnit->GetRange();
		for (int iDX = -iRange; iDX <= iRange; iDX++)
		{
			for (int iDY = -iRange; iDY <= iRange; iDY++)
			{
				CvPlot* pPlot = plotXYWithRangeCheck(pUnit->getX(), pUnit->getY(), iDX, iDY, iRange);
				if (!pPlot || !pPlot->isVisible(pUnit->getTeam()) || !pUnit->canRangeStrikeAt(pPlot->getX(), pPlot->getY()))
					continue;
				json.Open('{');
				json.Int("x", pPlot->getX());
				json.Int("y", pPlot->getY());
				json.Close('}');
			}
		}
		json.Close(']');
	}
	return Fields(json);
}

bool PipeViews::Handle(const Request& request, std::string& body)
{
	const std::string& msgType = request.type;
	if (msgType == "get_foreign_presence")
		body = ForeignPresence();
	else if (msgType == "get_unit_actions")
		body = UnitActions(request.iUnit);
	else if (msgType == "unit_action")
		body = UnitAction(request);
	else if (msgType == "get_settle_sites")
		body = SettleSites(request.iLimit);
	else if (msgType == "get_city")
		body = CityDetail(request.iCity);
	else if (msgType == "city_purchase")
		body = CityPurchase(request);
	else if (msgType == "city_buy_tile")
		body = CityBuyTile(request);
	else if (msgType == "city_focus")
		body = CityFocus(request);
	else if (msgType == "city_ranged_attack")
		body = CityAttack(request);
	else if (msgType == "get_diplomacy")
		body = Diplomacy();
	else if (msgType == "city_state_action")
		body = CityStateAction(request);
	else if (msgType == "answer_leader")
		body = PipeDiplomacy::Answer(request.iQuestion, request.iAnswer);
	else if (msgType == "talk_to_leader")
		body = PipeDiplomacy::Talk(static_cast<PlayerTypes>(request.iPlayer), request.topic, static_cast<PlayerTypes>(request.iAboutPlayer));
	else if (msgType == "test_leader_statement")
		body = PipeDiplomacy::TestStatement(static_cast<PlayerTypes>(request.iPlayer), request.iStatement, static_cast<PlayerTypes>(request.iAboutPlayer));
	else if (msgType == "get_resources")
		body = Resources();
	else if (msgType == "get_victory_progress")
		body = VictoryProgress();
	else if (msgType == "get_tech_tree")
		body = TechTree();
	else
		return false;
	return true;
}

std::string PipeViews::Progress(PlayerTypes ePlayer)
{
	CvPlayerAI& kPlayer = GET_PLAYER(ePlayer);

	int iRevealed = 0;
	int iImproved = 0;
	for (int i = 0; i < GC.getMap().numPlots(); i++)
	{
		CvPlot* pPlot = GC.getMap().plotByIndexUnchecked(i);
		if (pPlot->isRevealed(kPlayer.getTeam()))
			iRevealed++;
		if (pPlot->getOwner() == ePlayer && pPlot->getImprovementType() != NO_IMPROVEMENT && !pPlot->IsImprovementPillaged())
			iImproved++;
	}

	int iMilitary = 0;
	int iMilitaryResting = 0;
	int iWorkers = 0;
	int iWorkersResting = 0;
	int iSettlers = 0;
	int iLoop = 0;
	for (CvUnit* pUnit = kPlayer.firstUnit(&iLoop); pUnit != NULL; pUnit = kPlayer.nextUnit(&iLoop))
	{
		if (pUnit->isDelayedDeath())
			continue;
		const ActivityTypes eActivity = pUnit->GetActivityType();
		const bool bResting = eActivity == ACTIVITY_SLEEP || eActivity == ACTIVITY_HOLD || eActivity == ACTIVITY_HEAL || eActivity == ACTIVITY_SENTRY;
		const UnitAITypes eRole = pUnit->getUnitInfo().GetDefaultUnitAIType();
		if (eRole == UNITAI_WORKER || eRole == UNITAI_WORKER_SEA)
		{
			iWorkers++;
			// A worker that builds something has a mission
			if (bResting && pUnit->getBuildType() == NO_BUILD)
				iWorkersResting++;
		}
		else if (eRole == UNITAI_SETTLE)
			iSettlers++;
		else if (pUnit->IsCombatUnit())
		{
			iMilitary++;
			if (bResting)
				iMilitaryResting++;
		}
	}

	std::ostringstream os;
	os << ",\"revealed_tiles\":" << iRevealed
	   << ",\"improved_tiles\":" << iImproved
	   << ",\"treasury\":" << kPlayer.GetTreasury()->GetGold()
	   << ",\"gold_per_turn\":" << kPlayer.GetTreasury()->CalculateBaseNetGold()
	   << ",\"military_units\":" << iMilitary
	   << ",\"military_resting\":" << iMilitaryResting
	   << ",\"workers\":" << iWorkers
	   << ",\"workers_resting\":" << iWorkersResting
	   << ",\"settlers\":" << iSettlers;
	return os.str();
}

int PipeViews::VisibleEnemies()
{
	int iEnemies = 0;
	for (int i = 0; i < MAX_PLAYERS; i++)
	{
		CvPlayerAI& kOther = GET_PLAYER(static_cast<PlayerTypes>(i));
		if (!kOther.isAlive() || !GET_TEAM(MyTeam()).isAtWar(kOther.getTeam()))
			continue;
		int iLoop = 0;
		for (CvUnit* pUnit = kOther.firstUnit(&iLoop); pUnit != NULL; pUnit = kOther.nextUnit(&iLoop))
		{
			if (!pUnit->isDelayedDeath() && pUnit->IsCombatUnit() && pUnit->plot() && pUnit->plot()->isVisible(MyTeam()) && !pUnit->isInvisible(MyTeam(), false))
				iEnemies++;
		}
	}
	return iEnemies;
}

// The checks follow CvUnit::canRangeStrikeAt, in its order.
std::string PipeViews::WhyNoRangedAttack(const CvUnit* pUnit, int iX, int iY)
{
	const CvPlot* pTarget = GC.getMap().plot(iX, iY);
	if (!pTarget)
		return "That tile is not on the map";
	if (pUnit->GetBaseRangedCombatStrength() <= 0 || pUnit->GetRange() <= 0)
		return "This unit has no ranged attack";
	if (pUnit->isEmbarked())
		return "This unit is embarked and cannot fire";
	if (pUnit->isOutOfAttacks())
		return "This unit has no attack left this turn";
	if (!pUnit->canMove())
		return "This unit has no moves left this turn";
	if (!pUnit->isNativeDomain(pUnit->plot()))
		return "This unit cannot fire from the tile where it stands";
	if (!pUnit->canEndTurnAtPlot(pUnit->plot()))
		return "This unit shares its tile with another unit and cannot fire from there";

	std::ostringstream os;
	const int iDistance = plotDistance(*pUnit->plot(), *pTarget);
	if (iDistance > pUnit->GetRange())
	{
		os << "Out of range: the target is " << iDistance << " tiles away and this unit fires " << pUnit->GetRange();
		return os.str();
	}
	if (!pTarget->isVisible(pUnit->getTeam()))
		return "You do not see that tile now";
	if (!pUnit->canEverRangeStrikeAt(iX, iY, pUnit->plot(), false))
		return "No line of fire from where this unit stands: something is in the way, or it cannot fire at that kind of tile";
	if (pTarget->isCity())
		return "You are not at war with the owner of that city";
	return "There is no enemy on that tile that this unit can hit";
}

// The checks follow CvUnit::canHeal.
std::string PipeViews::WhyNoHeal(const CvUnit* pUnit)
{
	if (!pUnit->IsHurt())
		return "This unit is not hurt";
	if (pUnit->hasMoved() && !pUnit->isAlwaysHeal())
		return "This unit has already moved or fought this turn. Only a unit that has not can start to heal";
	if (!pUnit->canEndTurnAtPlot(pUnit->plot()))
		return "This unit shares its tile with another unit and cannot stay there";
	if (pUnit->plot()->needsEmbarkation(pUnit) && !pUnit->isCargo())
		return "This unit is embarked and cannot heal";
	return "This unit cannot heal on this tile";
}

// Same reach as the last step of CvHomelandAI::ExecuteExplorerMoves. That code also scores tiles that
// show nothing new, so "has a target" is not enough to know that there is something left to find.
bool PipeViews::HasSomethingToExplore(const CvUnit* pUnit)
{
	const TeamTypes eTeam = pUnit->getTeam();
	const int iSight = std::max(1, std::min(3, pUnit->visibilityRange()));
	SPathFinderUserData data(pUnit, CvUnit::MOVEFLAG_NO_ENEMY_TERRITORY | CvUnit::MOVEFLAG_MAXIMIZE_EXPLORE, 23);
	ReachablePlots reachable = GC.GetPathFinder().GetPlotsInReach(pUnit->getX(), pUnit->getY(), data);
	for (ReachablePlots::iterator it = reachable.begin(); it != reachable.end(); ++it)
	{
		const CvPlot* pPlot = GC.getMap().plotByIndexUnchecked(it->iPlotIndex);
		if (pPlot == pUnit->plot() || !pPlot->isRevealed(eTeam) || !pUnit->canEnterTerritory(pPlot->getTeam(), true))
			continue;
		if (EconomicAIHelpers::IsHighValueExploreTarget(pPlot, &GET_PLAYER(pUnit->getOwner()), pUnit))
			return true;
		for (int iI = RING0_PLOTS; iI < RING_PLOTS[iSight]; iI++)
		{
			const CvPlot* pSeen = iterateRingPlots(pPlot, iI);
			if (pSeen && !pSeen->isRevealed(eTeam) && pPlot->CanMaybeSeePlot(pSeen, eTeam))
				return true;
		}
	}
	return false;
}
