////////////////////////////////////////////////////////////////////////////
//	Module 		: alife_switch_manager_inline.h
//	Created 	: 25.12.2002
//  Modified 	: 12.05.2004
//	Author		: Dmitriy Iassenev
//	Description : ALife Simulator switch manager inline functions
////////////////////////////////////////////////////////////////////////////

#pragma once
#include "../xrEngine/IGame_Level.h" // kt (#772): g_kt_chunk
#include "../xrEngine/kt_priority.h"

IC CALifeSwitchManager::CALifeSwitchManager(xrServer* server, LPCSTR section) :
	inherited(server, section)
{
	m_switch_distance = pSettings->r_float(section, "switch_distance");
	m_switch_factor = pSettings->r_float(section, "switch_factor");
	set_switch_distance(m_switch_distance);
	seed(u32(CPU::QPC() & 0xffffffff));
}

// kt (#772 step 3, docs/world-priority.md 2.3): with the priority core the online and offline radii are at least -kt_gap
// metres apart (50) - of all that goes by them, the living and the things (the plan's 2.3): 10 % of a small radius let a
// squad at the edge come and go over and over (#771)
IC float CALifeSwitchManager::online_distance() const
{
	if (kt_prio::active() && m_offline_distance - m_online_distance < kt_prio::g_settings.gap_m)
		return (_max(0.f, m_online_distance - (kt_prio::g_settings.gap_m - (m_offline_distance - m_online_distance)) * .5f));
	return (m_online_distance);
}

IC float CALifeSwitchManager::offline_distance() const
{
	if (kt_prio::active() && m_offline_distance - m_online_distance < kt_prio::g_settings.gap_m)
		return (m_offline_distance + (kt_prio::g_settings.gap_m - (m_offline_distance - m_online_distance)) * .5f);
	return (m_offline_distance);
}

IC float CALifeSwitchManager::switch_distance() const
{
	return (m_switch_distance);
}

IC void CALifeSwitchManager::set_switch_distance(float switch_distance)
{
	m_switch_distance = switch_distance;
	m_online_distance = m_switch_distance * (1.f - m_switch_factor);
	m_offline_distance = m_switch_distance * (1.f + m_switch_factor);
}

IC void CALifeSwitchManager::set_switch_factor(float switch_factor)
{
	m_switch_factor = switch_factor;
	set_switch_distance(switch_distance());
}
