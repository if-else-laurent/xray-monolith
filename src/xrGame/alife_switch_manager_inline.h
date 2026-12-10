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
// squad at the edge come and go over and over (#771). The offline radius is widened by the whole gap and the online one
// is kept: the stand (10.12, 4494024a) found the hostile at the crossroads 12.0 -> 19.8 s late when both moved by half
// of it - a squad walking in came online 17 m nearer.
IC float CALifeSwitchManager::online_distance() const
{
	return (m_online_distance);
}

IC float CALifeSwitchManager::offline_distance() const
{
	if (kt_prio::active() && m_offline_distance - m_online_distance < kt_prio::g_settings.gap_m)
		return (m_online_distance + kt_prio::g_settings.gap_m);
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
