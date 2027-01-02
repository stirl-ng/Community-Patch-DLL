// PipeDecisions.cpp - the popup decisions of a player, as lists of options

#include "CvGameCoreDLLPCH.h"
#include "PipeDecisions.h"
#include "GameStatePipe.h"
#include "CvGame.h"
#include "CvGameCoreUtils.h"
#include "CvInfos.h"
#include "CvInternalGameCoreUtils.h"
#include "CvNotifications.h"
#include "CvPlayerAI.h"
#include "CvTeam.h"
#include "CvTypes.h"

#include <cstdlib>
#include <cstring>
#include <sstream>
#include <vector>

// must be included after all other headers
#include "LintFree.h"

namespace
{
	struct Option
	{
		std::string id;    // what Choose() takes
		std::string name;
		std::string help;
		std::string group; // for decisions with several parts, such as the beliefs of a religion
	};

	struct Decision
	{
		Decision() : iVotes(0) {}
		std::string kind;
		std::string tool; // the command that settles it, when that is not choose_decision
		int iVotes;       // votes left to cast
		std::vector<Option> options;
	};

	std::string ToString(int iValue)
	{
		std::ostringstream os;
		os << iValue;
		return os.str();
	}

	std::string Text(const char* szText)
	{
		return szText ? szText : "";
	}

	// Help texts of the game database are keys
	std::string Localized(const char* szKey)
	{
		return (szKey && szKey[0] != '\0') ? Text(GetLocalizedText(szKey).c_str()) : "";
	}

	void Add(Decision& decision, const std::string& id, const std::string& name, const std::string& help = "", const std::string& group = "")
	{
		Option option;
		option.id = id;
		option.name = name;
		option.help = help;
		option.group = group;
		decision.options.push_back(option);
	}

	void AddBeliefs(Decision& decision, const std::vector<BeliefTypes>& beliefs, const std::string& group = "")
	{
		for (size_t i = 0; i < beliefs.size(); i++)
		{
			CvBeliefEntry* pBelief = GC.GetGameBeliefs()->GetEntry(beliefs[i]);
			if (pBelief)
				Add(decision, ToString(beliefs[i]), Localized(pBelief->getShortDescription()), Localized(pBelief->GetDescription()), group);
		}
	}

	void AddTechs(Decision& decision, const CvPlayer& kPlayer, PlayerTypes eVictim)
	{
		for (int iTech = 0; iTech < GC.getNumTechInfos(); iTech++)
		{
			TechTypes eTech = static_cast<TechTypes>(iTech);
			CvTechEntry* pTech = GC.getTechInfo(eTech);
			if (!pTech)
				continue;
			if (eVictim == NO_PLAYER ? kPlayer.GetPlayerTechs()->CanResearchForFree(eTech) : kPlayer.canStealTech(eVictim, eTech))
				Add(decision, ToString(iTech), Text(pTech->GetDescription()));
		}
	}

	// The same list as the game's own popups
	void AddGreatPeople(Decision& decision, const CvPlayer& kPlayer, bool bMaya)
	{
		const int iPeople = GC.getInfoTypeForString("SPECIALUNIT_PEOPLE");
		const int iProphet = GC.getInfoTypeForString("UNIT_PROPHET");
		for (int iUnit = 0; iUnit < GC.getNumUnitInfos(); iUnit++)
		{
			UnitTypes eUnit = static_cast<UnitTypes>(iUnit);
			CvUnitEntry* pUnit = GC.getUnitInfo(eUnit);
			if (!pUnit || pUnit->GetSpecialUnitType() != iPeople || !kPlayer.canTrainUnit(eUnit, true, true, true, false))
				continue;
			if (iUnit == iProphet && !kPlayer.GetPlayerTraits()->IsProphetValid())
				continue;
			// The Maya take each kind of great person once
			if (bMaya && kPlayer.GetPlayerTraits()->GetUnitBaktun(eUnit) > 0 && !kPlayer.GetPlayerTraits()->IsFreeMayaGreatPersonChoice())
				continue;
			Add(decision, ToString(iUnit), Text(pUnit->GetDescription()));
		}
	}

	void AddArchaeology(Decision& decision, const CvPlayer& kPlayer)
	{
		CvPlayerCulture* pCulture = kPlayer.GetCulture();
		CvPlot* pPlot = pCulture->GetNextDigCompletePlot();
		if (pPlot)
		{
			const CvArchaeologyData record = pPlot->GetArchaeologicalRecord();
			if (pPlot->HasWrittenArtifact())
			{
				Add(decision, ToString(ARCHAEOLOGY_CULTURE_BOOST), "Read the text for culture now");
				if (pCulture->HasAvailableGreatWorkSlot(CvTypes::getGREAT_WORK_SLOT_LITERATURE()))
					Add(decision, ToString(ARCHAEOLOGY_ARTIFACT_WRITING), "Keep the text as a great work of writing");
			}
			else
			{
				Add(decision, ToString(ARCHAEOLOGY_LANDMARK), "Build a landmark on the site");
				if (pCulture->HasAvailableGreatWorkSlot(CvTypes::getGREAT_WORK_SLOT_ART_ARTIFACT()))
				{
					if (record.m_ePlayer1 != NO_PLAYER)
						Add(decision, ToString(ARCHAEOLOGY_ARTIFACT_PLAYER1), Text("Take an artifact of ") + GET_PLAYER(record.m_ePlayer1).getCivilizationShortDescription());
					if (record.m_ePlayer2 != NO_PLAYER && record.m_ePlayer2 != record.m_ePlayer1)
						Add(decision, ToString(ARCHAEOLOGY_ARTIFACT_PLAYER2), Text("Take an artifact of ") + GET_PLAYER(record.m_ePlayer2).getCivilizationShortDescription());
				}
			}
		}
		Add(decision, ToString(ARCHAEOLOGY_DO_NOTHING), "Leave the site as it is");
	}

	void AddIdeologies(Decision& decision, const CvPlayer& kPlayer)
	{
		for (int iBranch = 0; iBranch < GC.getNumPolicyBranchInfos(); iBranch++)
		{
			PolicyBranchTypes eBranch = static_cast<PolicyBranchTypes>(iBranch);
			CvPolicyBranchEntry* pBranch = GC.getPolicyBranchInfo(eBranch);
			if (pBranch && pBranch->IsPurchaseByLevel() && kPlayer.GetPlayerPolicies()->CanAdoptIdeology(eBranch))
				Add(decision, ToString(iBranch), Text(pBranch->GetDescription()), Localized(pBranch->GetHelp()));
		}
	}

	// Option IDs: enact:<resolution type>:<choice> and repeal:<resolution id>
	void AddProposals(Decision& decision, PlayerTypes ePlayer, CvLeague* pLeague)
	{
		for (int iResolution = 0; iResolution < GC.getNumResolutionInfos(); iResolution++)
		{
			ResolutionTypes eResolution = static_cast<ResolutionTypes>(iResolution);
			CvResolutionEntry* pInfo = GC.getResolutionInfo(eResolution);
			if (!pInfo)
				continue;
			std::vector<int> choices = pLeague->GetChoicesForDecision(pInfo->GetProposerDecision(), ePlayer);
			if (choices.empty())
				choices.push_back(LeagueHelpers::CHOICE_NONE);
			for (size_t i = 0; i < choices.size(); i++)
			{
				if (!pLeague->CanProposeEnact(eResolution, ePlayer, choices[i]))
					continue;
				Add(decision, "enact:" + ToString(iResolution) + ":" + ToString(choices[i]),
					Text(pLeague->GetResolutionName(eResolution, -1, choices[i], true).c_str()), Localized(pInfo->GetHelp()));
			}
		}

		ActiveResolutionList active = pLeague->GetActiveResolutions();
		for (size_t i = 0; i < active.size(); i++)
		{
			if (pLeague->CanProposeRepeal(active[i].GetID(), ePlayer))
				Add(decision, "repeal:" + ToString(active[i].GetID()), "Repeal: " + Text(active[i].GetName().c_str()));
		}
	}

	void AddVoteChoices(Decision& decision, PlayerTypes ePlayer, CvLeague* pLeague, CvVoterDecision* pDecision, const std::string& id, const std::string& name)
	{
		std::vector<int> choices = pLeague->GetChoicesForDecision(pDecision->GetType(), ePlayer);
		for (size_t i = 0; i < choices.size(); i++)
			Add(decision, id + ":" + ToString(choices[i]), Text(pLeague->GetTextForChoice(pDecision->GetType(), choices[i]).c_str()), "", name);
	}

	// Option IDs: enact:<proposal id>:<choice>, repeal:<resolution id>:<choice> and abstain
	void AddVotes(Decision& decision, PlayerTypes ePlayer, CvLeague* pLeague)
	{
		decision.iVotes = pLeague->GetRemainingVotesForMember(ePlayer);

		EnactProposalList enact = pLeague->GetEnactProposals();
		for (size_t i = 0; i < enact.size(); i++)
			AddVoteChoices(decision, ePlayer, pLeague, enact[i].GetVoterDecision(), "enact:" + ToString(enact[i].GetID()), Text(enact[i].GetProposalName().c_str()));

		RepealProposalList repeal = pLeague->GetRepealProposals();
		for (size_t i = 0; i < repeal.size(); i++)
			AddVoteChoices(decision, ePlayer, pLeague, repeal[i].GetRepealDecision(), "repeal:" + ToString(repeal[i].GetTargetResolutionID()), Text(repeal[i].GetProposalName().c_str()));

		Add(decision, "abstain", "Do not cast these votes");
	}

	// Fills in the decision behind one blocker. Returns false for blockers that have their own command.
	bool Describe(PlayerTypes ePlayer, const CvNotifications::EndTurnBlocker& blocker, Decision& decision)
	{
		const CvPlayer& kPlayer = GET_PLAYER(ePlayer);
		CvGameReligions* pReligions = GC.getGame().GetGameReligions();

		switch (blocker.eBlockingType)
		{
		case ENDTURN_BLOCKING_FREE_TECH:
			decision.kind = "free_tech";
			AddTechs(decision, kPlayer, NO_PLAYER);
			return true;

		case ENDTURN_BLOCKING_STEAL_TECH:
			// One notification for each civ to steal from
			if (blocker.iGameDataIndex < 0 || blocker.iGameDataIndex >= MAX_MAJOR_CIVS)
				return false;
			decision.kind = "steal_tech:" + ToString(blocker.iGameDataIndex);
			AddTechs(decision, kPlayer, static_cast<PlayerTypes>(blocker.iGameDataIndex));
			return true;

		case ENDTURN_BLOCKING_FREE_ITEMS:
			decision.kind = "free_great_person";
			AddGreatPeople(decision, kPlayer, false);
			return true;

		case ENDTURN_BLOCKING_MAYA_LONG_COUNT:
			decision.kind = "maya_great_person";
			AddGreatPeople(decision, kPlayer, true);
			return true;

		case ENDTURN_BLOCKING_FAITH_GREAT_PERSON:
			decision.kind = "faith_great_person";
			AddGreatPeople(decision, kPlayer, false);
			return true;

		case ENDTURN_BLOCKING_CHOOSE_ARCHAEOLOGY:
			decision.kind = "archaeology";
			AddArchaeology(decision, kPlayer);
			return true;

		case ENDTURN_BLOCKING_CHOOSE_IDEOLOGY:
			decision.kind = "ideology";
			AddIdeologies(decision, kPlayer);
			return true;

		case ENDTURN_BLOCKING_FOUND_PANTHEON:
			decision.kind = "pantheon";
			AddBeliefs(decision, pReligions->GetAvailablePantheonBeliefs(ePlayer));
			return true;

		case ENDTURN_BLOCKING_ADD_REFORMATION_BELIEF:
			decision.kind = "reformation_belief";
			AddBeliefs(decision, pReligions->GetAvailableReformationBeliefs(ePlayer, pReligions->GetReligionCreatedByPlayer(ePlayer)));
			return true;

		case ENDTURN_BLOCKING_FOUND_RELIGION:
			decision.kind = "found_religion";
			decision.tool = "found_religion";
			for (int iReligion = RELIGION_PANTHEON + 1; iReligion < GC.getNumReligionInfos(); iReligion++)
			{
				CvReligionEntry* pReligion = GC.getReligionInfo(static_cast<ReligionTypes>(iReligion));
				if (pReligion && !pReligions->GetReligion(static_cast<ReligionTypes>(iReligion), NO_PLAYER))
					Add(decision, ToString(iReligion), Text(pReligion->GetDescription()), "", "religion");
			}
			if (!pReligions->HasCreatedPantheon(ePlayer))
				AddBeliefs(decision, pReligions->GetAvailablePantheonBeliefs(ePlayer), "pantheon belief");
			AddBeliefs(decision, pReligions->GetAvailableFounderBeliefs(ePlayer), "founder belief");
			AddBeliefs(decision, pReligions->GetAvailableFollowerBeliefs(ePlayer), "follower belief");
			if (kPlayer.GetPlayerTraits()->IsBonusReligiousBelief())
				AddBeliefs(decision, pReligions->GetAvailableBonusBeliefs(ePlayer), "bonus belief");
			return true;

		case ENDTURN_BLOCKING_ENHANCE_RELIGION:
		{
			ReligionTypes eReligion = pReligions->GetReligionCreatedByPlayer(ePlayer);
			decision.kind = "enhance_religion";
			decision.tool = "enhance_religion";
			AddBeliefs(decision, pReligions->GetAvailableFollowerBeliefs(ePlayer, eReligion), "follower belief");
			AddBeliefs(decision, pReligions->GetAvailableEnhancerBeliefs(ePlayer, eReligion), "enhancer belief");
			return true;
		}

		case ENDTURN_BLOCKING_LEAGUE_CALL_FOR_PROPOSALS:
		case ENDTURN_BLOCKING_LEAGUE_CALL_FOR_VOTES:
		{
			CvLeague* pLeague = GC.getGame().GetGameLeagues()->GetActiveLeague();
			if (!pLeague)
				return false;
			if (blocker.eBlockingType == ENDTURN_BLOCKING_LEAGUE_CALL_FOR_VOTES)
			{
				decision.kind = "league_vote";
				AddVotes(decision, ePlayer, pLeague);
			}
			else
			{
				decision.kind = "league_proposal";
				AddProposals(decision, ePlayer, pLeague);
			}
			return true;
		}

		default:
			return false;
		}
	}

	std::vector<Decision> Open(PlayerTypes ePlayer)
	{
		std::vector<Decision> decisions;
		CvPlayer& kPlayer = GET_PLAYER(ePlayer);
		if (!kPlayer.isAlive() || !kPlayer.GetNotifications())
			return decisions;

		std::vector<CvNotifications::EndTurnBlocker> blockers;
		kPlayer.GetNotifications()->GetAllEndTurnBlockers(blockers);
		for (size_t i = 0; i < blockers.size(); i++)
		{
			Decision decision;
			if (!Describe(ePlayer, blockers[i], decision))
				continue;
			// Two notifications can be about the same decision
			bool bKnown = false;
			for (size_t j = 0; j < decisions.size(); j++)
				bKnown = bKnown || decisions[j].kind == decision.kind;
			if (!bKnown)
				decisions.push_back(decision);
		}
		return decisions;
	}

	// The numbers in "enact:4:1", in order
	std::vector<int> Numbers(const std::string& option)
	{
		std::vector<int> numbers;
		size_t start = option.find(':');
		while (start != std::string::npos)
		{
			numbers.push_back(atoi(option.c_str() + start + 1));
			start = option.find(':', start + 1);
		}
		return numbers;
	}

	bool StartsWith(const std::string& text, const char* szPrefix)
	{
		return text.compare(0, strlen(szPrefix), szPrefix) == 0;
	}

	void SpawnGreatPerson(CvPlayer& kPlayer, UnitTypes eUnit, bool bCountAsProphet, bool bFree)
	{
		CvCity* pCity = kPlayer.GetGreatPersonSpawnCity(eUnit);
		if (pCity)
			pCity->GetCityCitizens()->DoSpawnGreatPerson(eUnit, true, bCountAsProphet, bFree);
	}

	// Same calls as CvDllNetMessageHandler, which answers the game's own popups
	void Apply(PlayerTypes ePlayer, const std::string& kind, const std::string& option, int iVotes)
	{
		CvPlayerAI& kPlayer = GET_PLAYER(ePlayer);
		CvTeam& kTeam = GET_TEAM(kPlayer.getTeam());
		CvGameReligions* pReligions = GC.getGame().GetGameReligions();
		CvLeague* pLeague = GC.getGame().GetGameLeagues()->GetActiveLeague();
		const int iOption = atoi(option.c_str());
		const std::vector<int> numbers = Numbers(option);

		if (kind == "free_tech")
		{
			kTeam.setHasTech(static_cast<TechTypes>(iOption), true, ePlayer, true, true);
			kPlayer.SetNumFreeTechs(std::max(0, kPlayer.GetNumFreeTechs() - 1));
		}
		else if (StartsWith(kind, "steal_tech:"))
		{
			kTeam.setHasTech(static_cast<TechTypes>(iOption), true, ePlayer, true, true);
			kPlayer.GetEspionage()->m_aiNumTechsToStealList[Numbers(kind)[0]]--;
		}
		else if (kind == "free_great_person")
		{
			SpawnGreatPerson(kPlayer, static_cast<UnitTypes>(iOption), false, MOD_GLOBAL_TRULY_FREE_GP);
			kPlayer.ChangeNumFreeGreatPeople(-1);
		}
		else if (kind == "maya_great_person")
		{
			SpawnGreatPerson(kPlayer, static_cast<UnitTypes>(iOption), false, MOD_GLOBAL_TRULY_FREE_GP);
			kPlayer.ChangeNumMayaBoosts(-1);
			kPlayer.GetPlayerTraits()->SetUnitBaktun(static_cast<UnitTypes>(iOption));
		}
		else if (kind == "faith_great_person")
		{
			SpawnGreatPerson(kPlayer, static_cast<UnitTypes>(iOption), true, false);
			kPlayer.ChangeNumFaithGreatPeople(-1);
		}
		else if (kind == "archaeology")
		{
			kPlayer.GetCulture()->DoArchaeologyChoice(static_cast<ArchaeologyChoiceType>(iOption));
		}
		else if (kind == "ideology")
		{
			kPlayer.GetPlayerPolicies()->SetPolicyBranchUnlocked(static_cast<PolicyBranchTypes>(iOption), true, false);
		}
		else if (kind == "pantheon")
		{
			pReligions->FoundPantheon(ePlayer, static_cast<BeliefTypes>(iOption));
		}
		else if (kind == "reformation_belief")
		{
			pReligions->AddReformationBelief(ePlayer, pReligions->GetReligionCreatedByPlayer(ePlayer), static_cast<BeliefTypes>(iOption));
		}
		else if (kind == "league_proposal")
		{
			if (StartsWith(option, "enact:"))
				pLeague->DoProposeEnact(static_cast<ResolutionTypes>(numbers[0]), ePlayer, numbers[1]);
			else
				pLeague->DoProposeRepeal(numbers[0], ePlayer);
		}
		else if (kind == "league_vote")
		{
			if (option == "abstain")
				pLeague->DoVoteAbstain(ePlayer, iVotes);
			else if (StartsWith(option, "enact:"))
				pLeague->DoVoteEnact(numbers[0], ePlayer, iVotes, numbers[1]);
			else
				pLeague->DoVoteRepeal(numbers[0], ePlayer, iVotes, numbers[1]);
		}
	}
}

std::string PipeDecisions::ListJson(PlayerTypes ePlayer)
{
	std::vector<Decision> decisions = Open(ePlayer);
	std::ostringstream os;
	os << "[";
	for (size_t i = 0; i < decisions.size(); i++)
	{
		const Decision& decision = decisions[i];
		if (i > 0) os << ",";
		os << "{\"kind\":\"" << decision.kind << "\"";
		if (!decision.tool.empty())
			os << ",\"tool\":\"" << decision.tool << "\"";
		if (decision.iVotes > 0)
			os << ",\"votes\":" << decision.iVotes;
		os << ",\"options\":[";
		for (size_t j = 0; j < decision.options.size(); j++)
		{
			const Option& option = decision.options[j];
			if (j > 0) os << ",";
			os << "{\"option\":\"" << option.id << "\",\"name\":\"" << PipeJson::Escape(option.name) << "\"";
			if (!option.help.empty())
				os << ",\"help\":\"" << PipeJson::Escape(option.help) << "\"";
			if (!option.group.empty())
				os << ",\"group\":\"" << PipeJson::Escape(option.group) << "\"";
			os << "}";
		}
		os << "]}";
	}
	os << "]";
	return os.str();
}

std::string PipeDecisions::Choose(PlayerTypes ePlayer, const std::string& kind, const std::string& option, int iVotes)
{
	std::vector<Decision> decisions = Open(ePlayer);
	for (size_t i = 0; i < decisions.size(); i++)
	{
		if (decisions[i].kind != kind)
			continue;
		if (!decisions[i].tool.empty())
			return "This decision has its own command: " + decisions[i].tool;
		for (size_t j = 0; j < decisions[i].options.size(); j++)
		{
			if (decisions[i].options[j].id != option)
				continue;
			if (kind == "league_vote" && (iVotes < 1 || iVotes > decisions[i].iVotes))
				return "votes must be between 1 and " + ToString(decisions[i].iVotes);
			Apply(ePlayer, kind, option, iVotes);
			return "";
		}
		return "No such option for this decision";
	}
	return "No such decision is open";
}

std::string PipeDecisions::CheckPicks(PlayerTypes ePlayer, const std::string& kind, const std::vector<std::pair<std::string, int> >& picks)
{
	std::vector<Decision> decisions = Open(ePlayer);
	for (size_t i = 0; i < decisions.size(); i++)
	{
		const std::vector<Option>& options = decisions[i].options;
		if (decisions[i].kind != kind)
			continue;
		for (size_t j = 0; j < picks.size(); j++)
		{
			bool bListed = false;
			bool bGroup = false;
			for (size_t k = 0; k < options.size(); k++)
			{
				if (options[k].group != picks[j].first)
					continue;
				bGroup = true;
				bListed = bListed || options[k].id == ToString(picks[j].second);
			}
			if (bGroup && !bListed)
				return ToString(picks[j].second) + " is not an available " + picks[j].first + ". get_decisions lists them.";
			if (!bGroup && picks[j].second >= 0)
				return "No " + picks[j].first + " can be chosen now";
			for (size_t k = 0; k < j; k++)
			{
				if (picks[j].second >= 0 && picks[k].second == picks[j].second && picks[k].first != "religion")
					return "The same belief cannot be taken twice";
			}
		}
		return "";
	}
	return "This is not open now. A Great Prophet must first do it in a city (see get_unit_actions).";
}

CvCity* PipeDecisions::FoundingCity(PlayerTypes ePlayer)
{
	CvPlayer& kPlayer = GET_PLAYER(ePlayer);
	if (!kPlayer.GetNotifications())
		return NULL;
	std::vector<CvNotifications::EndTurnBlocker> blockers;
	kPlayer.GetNotifications()->GetAllEndTurnBlockers(blockers);
	for (size_t i = 0; i < blockers.size(); i++)
	{
		if (blockers[i].eBlockingType == ENDTURN_BLOCKING_FOUND_RELIGION)
			return kPlayer.getCity(blockers[i].iExtraGameData);
	}
	return NULL;
}
