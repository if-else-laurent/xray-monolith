#include "stdafx.h"
#include <typeinfo> // kt (#942): UpdateCL by class
#include "igame_level.h"
#include "igame_persistent.h"

#include "xrSheduler.h"
#include "xr_object_list.h"
#include "../xrCore/kt_env.h" // kt [perf] #925: -kt_debug
#include "kt_priority.h" // kt (#772)
#include "std_classes.h"

#include "xr_object.h"
#include "../xrCore/net_utils.h"

#include "CustomHUD.h"

ENGINE_API void (*g_kt_orphan_child)(CObject* parent, CObject* child) = nullptr; // kt (#383), see xr_object_list.h
static bool kt_unloading = false; // kt (#383): Unload destroys what is left in any order - no owner lets go there
ENGINE_API u32 g_kt_relcase_batch = 64; // kt (#771), see xr_object_list.h
ENGINE_API u32 g_kt_destroy_per_frame = 0;
ENGINE_API float g_kt_destroy_budget_ms = 0.f;
ENGINE_API KtDestroyParts g_kt_destroy_parts = {};

// kt (#771): per section - objects and ms of net_Destroy + Destroy, for -kt_destroy_parts
namespace
{
struct KtSectionCost
{
	u32 n;
	float ms;
};
xr_map<shared_str, KtSectionCost> s_kt_destroy_sections;

void kt_destroy_parts_flush(bool print)
{
	KtDestroyParts& p = g_kt_destroy_parts;
	if (print && p.n >= 64)
	{
		const float total = p.relcase + p.sound + p.callbacks + p.hud + p.net_destroy + p.free;
		Msg("* [kt destroy parts] %u objects %.1f ms (%.3f ms each): relcase %.1f (%u live), sound %.1f, callbacks %.1f (%u), "
		    "hud %.1f, net_Destroy %.1f [functor %.1f, inherited %.1f, level %.1f, binder %.1f, lua %.1f, own class %.1f], free %.1f",
		    p.n, total, total / p.n, p.relcase, p.live, p.sound, p.callbacks, p.relcase_callbacks, p.hud, p.net_destroy,
		    p.g_functor, p.g_inherited, p.g_level, p.g_binder, p.g_lua,
		    p.net_destroy - (p.g_functor + p.g_inherited + p.g_level + p.g_binder + p.g_lua), p.free);
		xr_vector<std::pair<float, const shared_str*>> dear;
		for (const auto& s : s_kt_destroy_sections)
			dear.push_back({s.second.ms, &s.first});
		std::sort(dear.begin(), dear.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
		string1024 line = "";
		for (size_t i = 0; i < dear.size() && i < 8; ++i)
		{
			const KtSectionCost& c = s_kt_destroy_sections[*dear[i].second];
			string128 one;
			xr_sprintf(one, "%s %s x%u %.1f ms", i ? "," : "", dear[i].second->c_str(), c.n, c.ms);
			xr_strcat(line, one);
		}
		Msg("* [kt destroy parts] dearest:%s (%u sections)", line, u32(s_kt_destroy_sections.size()));
	}
	const int on = p.on;
	p = {};
	p.on = on;
	s_kt_destroy_sections.clear();
}
}

static void kt_destroy_keys()
{
	static bool read = false;
	if (read) return;
	read = true;
	if (strstr(Core.Params, "-kt_destroy_parts")) g_kt_destroy_parts.on = 1;
	if (LPCSTR k = strstr(Core.Params, "-kt_relcase_batch ")) sscanf(k + 18, "%u", &g_kt_relcase_batch);
	if (LPCSTR k = strstr(Core.Params, "-kt_destroy_per_frame ")) sscanf(k + 22, "%u", &g_kt_destroy_per_frame);
	if (LPCSTR k = strstr(Core.Params, "-kt_destroy_budget ")) sscanf(k + 19, "%f", &g_kt_destroy_budget_ms);
	if (!g_kt_relcase_batch) g_kt_relcase_batch = 1;
	// kt [perf] #925: the lines are our debug - only with -kt_debug or when a key changed the default
	if (kt::param("-kt_debug") || g_kt_relcase_batch != 64 || g_kt_destroy_per_frame)
		Msg("* [kt destroy] live objects are told of departing ones %u at a time; %s", g_kt_relcase_batch,
		    g_kt_destroy_per_frame ? "the destroy queue is capped a frame (-kt_destroy_per_frame)" : "the destroy queue goes whole each frame");
	if (g_kt_destroy_per_frame) Msg("* [kt destroy] at most %u objects of the destroy queue go in a frame", g_kt_destroy_per_frame);
	if (g_kt_destroy_budget_ms > 0.f) Msg("* [kt destroy] the destroy queue stops in a frame after %.1f ms, a batch at least", g_kt_destroy_budget_ms);
}

class fClassEQ
{
	CLASS_ID cls;
public:
	fClassEQ(CLASS_ID C) : cls(C)
	{
	};
	IC bool operator()(CObject* O) { return cls == O->CLS_ID; }
};
#ifdef DEBUG
BOOL debug_destroy = TRUE;
#endif

CObjectList::CObjectList() :
	m_owner_thread_id(GetCurrentThreadId())
{
	kt_destroy_keys();
	ZeroMemory(map_NETID, 0xffff * sizeof(CObject*));
}

CObjectList::~CObjectList()
{
	R_ASSERT(objects_active.empty());
	R_ASSERT(objects_sleeping.empty());
    ProcessDestroyQueueImpl(force_destroy_queue);
    ProcessDestroyQueueImpl(destroy_queue);
    // kt (#771): what was queued while the queues went is let go unprocessed, as the old clear() of the queue did
    force_destroy_queue.clear();
    destroy_queue.clear();
    R_ASSERT(destroy_queue.empty());
    R_ASSERT(force_destroy_queue.empty());
	//. R_ASSERT ( map_NETID.empty() );

    ClearProcessDestroyQueueFromDevice();
}

CObject* CObjectList::FindObjectByName(shared_str name)
{
	for (Objects::iterator I = objects_active.begin(); I != objects_active.end(); I++)
		if ((*I)->cName().equal(name)) return (*I);
	for (Objects::iterator I = objects_sleeping.begin(); I != objects_sleeping.end(); I++)
		if ((*I)->cName().equal(name)) return (*I);
	return NULL;
}

CObject* CObjectList::FindObjectByName(LPCSTR name)
{
	return FindObjectByName(shared_str(name));
}

CObject* CObjectList::FindObjectByCLS_ID(CLASS_ID cls)
{
	{
		Objects::iterator O = std::find_if(objects_active.begin(), objects_active.end(), fClassEQ(cls));
		if (O != objects_active.end()) return *O;
	}
	{
		Objects::iterator O = std::find_if(objects_sleeping.begin(), objects_sleeping.end(), fClassEQ(cls));
		if (O != objects_sleeping.end()) return *O;
	}

	return NULL;
}


void CObjectList::o_remove(Objects& v, CObject* O)
{
	//. if(O->ID()==1026)
	//. {
	//. Log("ahtung");
	//. }
	Objects::iterator _i = std::find(v.begin(), v.end(), O);
	VERIFY(_i != v.end());
	v.erase(_i);
	//. Msg("---o_remove[%s][%d]", O->cName().c_str(), O->ID() );
}

void CObjectList::o_activate(CObject* O)
{
	VERIFY(O && O->processing_enabled());
	o_remove(objects_sleeping, O);
	objects_active.push_back(O);
	O->MakeMeCrow();
}

void CObjectList::o_sleep(CObject* O)
{
	VERIFY(O && !O->processing_enabled());
	o_remove(objects_active, O);
	objects_sleeping.push_back(O);
	O->MakeMeCrow();
}

void CObjectList::SingleUpdate(CObject* O)
{
	if (Device.dwFrame == O->dwFrame_UpdateCL)
	{
#ifdef DEBUG
		// if (O->getDestroy())
		// Msg ("- !!!processing_enabled ->destroy_queue.push_back %s[%d] frame [%d]",O->cName().c_str(), O->ID(), Device.dwFrame);
#endif // #ifdef DEBUG

		return;
	}

	if (!O->processing_enabled())
	{
#ifdef DEBUG
		// if (O->getDestroy())
		// Msg ("- !!!processing_enabled ->destroy_queue.push_back %s[%d] frame [%d]",O->cName().c_str(), O->ID(), Device.dwFrame);
#endif // #ifdef DEBUG

		return;
	}

	if (O->H_Parent())
		SingleUpdate(O->H_Parent());

	Device.Statistic->UpdateClient_updated++;
	O->dwFrame_UpdateCL = Device.dwFrame;

	// Msg ("[%d][0x%08x]IAmNotACrowAnyMore (CObjectList::SingleUpdate)", Device.dwFrame, fast_dynamic_cast<void*>(O));

	if (g_kt_frame.zones_on())
	{
		// kt (#942): UpdateCL by class for the minute's top (the parent's own update above is counted on its own)
		LPCSTR name = typeid(*O).name(); // before the call: an object may go away in it
		const u64 start = CPU::QPC();
		O->UpdateCL();
		const u64 t = CPU::QPC() - start;
		g_kt_frame.probes++;
		g_kt_frame.objects_updated++;
		g_kt_tally_objects.add(name, 0, name, t);
	}
	else
		O->UpdateCL();
#ifdef DEBUG
	VERIFY3(O->dbg_update_cl == Device.dwFrame, "Broken sequence of calls to 'UpdateCL'", *O->cName());
#endif
#if 0//ndef DEBUG
	__try
	{
#endif
		if (O->H_Parent() && (O->H_Parent()->getDestroy() || O->H_Root()->getDestroy()))
		{
			// Push to destroy-queue if it isn't here already
			Msg("! ERROR: incorrect destroy sequence for object[%d:%s], section[%s], parent[%d:%s]", O->ID(), *O->cName(),
				*O->cNameSect(), O->H_Parent()->ID(), *O->H_Parent()->cName());
		}
#if 0//ndef DEBUG
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		CObject* parent_obj = O->H_Parent();
		CObject* root_obj = O->H_Root();
		Msg("! ERROR: going to crush: [%d:%s], section[%s], parent_obj_addr[0x%08x], root_obj_addr[0x%08x]", O->ID(), *O->cName(), *O->cNameSect(), *((u32*)&parent_obj), *((u32*)&root_obj));
		if (parent_obj)
		{
			__try
			{
				Msg("! Parent object: [%d:%s], section[%s]",
					parent_obj->ID(),
					parent_obj->cName().c_str(),
					parent_obj->cNameSect().c_str());

			}
			__except (EXCEPTION_EXECUTE_HANDLER)
			{
				Msg("! Failed to get parent object info.");
			}
		}
		if (root_obj)
		{
			__try
			{
				Msg("! Root object: [%d:%s], section[%s]",
					root_obj->ID(),
					root_obj->cName().c_str(),
					root_obj->cNameSect().c_str());
			}
			__except (EXCEPTION_EXECUTE_HANDLER)
			{
				Msg("! Failed to get root object info.");
			}
		}
		R_ASSERT(false);
	} //end of __except
#endif

#ifdef DEBUG
	// if (O->getDestroy())
	// Msg ("- !!!processing_enabled ->destroy_queue.push_back %s[%d] frame [%d]",O->cName().c_str(), O->ID(), Device.dwFrame);
#endif // #ifdef DEBUG
}

void CObjectList::clear_crow_vec(Objects& o)
{
	for (u32 _it = 0; _it < o.size(); _it++)
	{
		// Msg ("[%d][0x%08x]IAmNotACrowAnyMore (clear_crow_vec)", Device.dwFrame, fast_dynamic_cast<void*>(o[_it]));
		o[_it]->IAmNotACrowAnyMore();
	}
	o.clear_not_free();
}

extern BOOL mt_Scheduler;
void CObjectList::Update(bool bForce)
{
	PROF_EVENT("CObjectList::Update", PROF_CAT(GameLogic));
	PROF_TAG("objects active", objects_active.size());
	if (!Device.Paused() || bForce)
	{
		// Clients
		if (Device.fTimeDelta > EPS_S || bForce)
		{
			// Select Crow-Mode
			Device.Statistic->UpdateClient_updated = 0;
			Objects workload;
			workload.reserve(objects_active.capacity());

			{
				PROF_EVENT("CObjectList::Update/Crows", PROF_CAT(GameLogic));
				Objects& crows = m_crows[0];
				{
					Objects& crows1 = m_crows[1];
					crows.insert(crows.end(), crows1.begin(), crows1.end());
					crows1.clear_not_free();
				}

				Device.Statistic->UpdateClient_crows = crows.size();
				Objects* required_workload;
				if (!psDeviceFlags.test(rsDisableObjectsAsCrows))
					required_workload = &crows;
				else
				{
					required_workload = &objects_active;
					clear_crow_vec(crows);
				}

				Device.Statistic->UpdateClient.Begin();
				Device.Statistic->UpdateClient_active = objects_active.size();
				Device.Statistic->UpdateClient_total = objects_active.size() + objects_sleeping.size();

				{
					PROF_EVENT("CObjectList::Update/CopyWorkload", PROF_CAT(GameLogic));
					workload = *required_workload;
				}

				crows.clear_not_free();

				for (const auto obj : workload)
				{
					obj->IAmNotACrowAnyMore();
					obj->dwFrame_AsCrow = u32(-1);
				}
			}

			{
				PROF_EVENT("CObjectList::Update/SingleUpdate", PROF_CAT(GameLogic));
				for (const auto obj : workload)
				{
					SingleUpdate(obj);
				}
			}

			Device.Statistic->UpdateClient.End();
		}
	}

	// Destroy
    ProcessDestroyQueueImpl(force_destroy_queue);
    if (mt_Scheduler)
    {
        xrCriticalSectionGuard guard(&Device.seqParallelBeforRenderCS);
        Device.seqParallelBeforRender.push_back(xr_make_delegate(this, &CObjectList::ProcessDestroyQueue));
    }
    else
        ProcessDestroyQueue();
}

void CObjectList::ProcessDestroyQueueWhole()
{
    ProcessDestroyQueueImpl(force_destroy_queue);
    ProcessDestroyQueueImpl(destroy_queue);
}

void CObjectList::ProcessDestroyQueue()
{
    // kt (#772 step 3): with the priority core leaving goes last, from what the frame's entering left (at least
    // -kt_unload_min ms; -kt_destroy_budget, when set, is a fixed budget as before), the least important first
    if (kt_prio::active())
    {
        kt_order_destroy_queue();
        CTimer spent;
        spent.Start();
        const size_t before = destroy_queue.size();
        ProcessDestroyQueueImpl(destroy_queue, g_kt_destroy_per_frame, kt_prio::unload_allowance());
        kt_prio::unload_spent(spent.GetElapsed_sec() * 1000.f, u32(before > destroy_queue.size() ? before - destroy_queue.size() : 0));
        return;
    }
    ProcessDestroyQueueImpl(destroy_queue, g_kt_destroy_per_frame, g_kt_destroy_budget_ms);
}

// kt (#772 step 3): the destroy queue goes from its end, so the least important are put there: the same key as for
// entering, the other way round (docs/world-priority.md 2.2). Ordered only when it will not all go in one batch.
void CObjectList::kt_order_destroy_queue()
{
    if (!kt_prio::g_key_of || destroy_queue.size() <= 16)
        return;
    struct One
    {
        CObject* O;
        kt_prio::Key key;
    };
    xr_vector<One> ones;
    ones.reserve(destroy_queue.size());
    for (CObject* O : destroy_queue)
    {
        kt_prio::Collection c = kt_prio::items;
        kt_prio::Key key = 0;
        kt_prio::g_key_of(O, c, key);
        // the collections by their rank too: a squad's stalker stays after a box of the same nearness
        u32 r = 0;
        while (r < kt_prio::count && kt_prio::rank[r] != c)
            ++r;
        ones.push_back({O, key + kt_prio::Key(kt_prio::count - r) * 100000000000ull});
    }
    // the most important first, the least important at the end - they go first
    std::stable_sort(ones.begin(), ones.end(), [](const One& a, const One& b) { return a.key > b.key; });
    for (size_t i = 0; i < ones.size(); ++i)
        destroy_queue[i] = ones[i].O;
}

void CObjectList::ProcessDestroyQueueImpl(Objects& queue, u32 cap, float budget_ms)
{
    if (!queue.empty())
    {
        PROF_EVENT("CObjectList::Update/destroy_queue", PROF_CAT(GameLogic));
        KtFrameScope kt_cost(KtFrameCost::destroy); // kt: objects going offline (KtFrameCost)
        // kt (#771): the objects of this call are taken out of the queue first: what is queued while they go (a
        // child set to destroy by its parent's net_Destroy) waits for the next call instead of being cleared
        // unprocessed with the rest of the queue, as it was. With a cap, the queue's last ones go - the order was
        // always from the end.
        Objects work;
        if (cap && queue.size() > cap)
        {
            work.assign(queue.end() - cap, queue.end());
            queue.resize(queue.size() - cap);
        }
        else
            work.swap(queue);
        if (kt_cost.on) g_kt_frame.destroy_objects += work.size();

        // kt (#772): with a time budget the queue stops between batches once it is spent; the rest goes back to the
        // queue's end and goes first next frame. One batch always goes, so the queue never stands.
        // kt (#771): under a budget the batch is sized by what is left of it. A visit of the live objects (the batch's
        // relcase) costs the same for 8 departing objects as for 64 - with 16 a batch, as it was, the visits were 30 % of
        // a mass offline (GAMMA copy 11.12: relcase 209 ms of 717 at 4 ms a frame, 67 of 331 without a budget) - the
        // rest is per object. Both are measured as the queue goes (running averages); a batch is 16 objects at least (as
        // before, so a busy frame's queue goes no slower), at most twice the previous one (the queue is ordered cheap
        // things last, so they go first and pull the average down before the stalkers come), and the next batch goes only
        // when it is expected to fit what is left.
        static float s_walk_ms = 1.f, s_obj_ms = 0.1f;
        const int most = int(g_kt_relcase_batch ? g_kt_relcase_batch : 1);
        const int least = _min(16, most);
        int prev = least;
        auto batch_for = [&](float left) -> int
        {
            if (budget_ms <= 0.f) return most;
            const int n = int((left - s_walk_ms) / _max(s_obj_ms, 0.001f));
            prev = _max(least, _min(_min(most, 2 * prev), n));
            return prev;
        };
        CTimer kt_spent, kt_step;
        if (budget_ms > 0.f) kt_spent.Start();
        int batch = batch_for(budget_ms);
        for (int end = int(work.size()); end > 0;)
        {
            if (budget_ms > 0.f && end < int(work.size()))
            {
                const float left = budget_ms - kt_spent.GetElapsed_sec() * 1000.f;
                batch = batch_for(left);
                if (left <= 0.f || left < s_walk_ms + s_obj_ms * batch * 0.5f)
                {
                    queue.insert(queue.end(), work.begin(), work.begin() + end);
                    if (kt_cost.on) g_kt_frame.destroy_objects -= end;
                    break;
                }
            }
            const int begin = end > batch ? end - batch : 0;
            if (budget_ms > 0.f) kt_step.Start();
            // kt (#771, Anomaly/GAMMA/Monolith): every live object is told of the batch's departing objects in one
            // visit, not visited once per departing object (11 thousand live x 2-3 thousand departing was 1.2-2.2 s
            // in a frame). The departing ones of a batch are still live here and are told of one another, the
            // first to go included (it was not told of those after it: it had left the list).
            KtDestroyParts& kp = g_kt_destroy_parts;
            const bool kt_parts = kp.on != 0;
            CTimer kt_part;
            if (kt_parts)
            {
                kp.n += u32(end - begin);
                kp.live = u32(objects_active.size() + objects_sleeping.size());
                kp.relcase_callbacks = u32(m_relcase_callbacks.size());
                kt_part.Start();
            }
            {
                PROF_EVENT("CObjectList::destroy_queue/relcase", PROF_CAT(GameLogic));
                for (const auto oit : objects_active)
                    for (int it = end - 1; it >= begin; it--)
                        oit->net_Relcase(work[it]);

                for (const auto oit : objects_sleeping)
                    for (int it = end - 1; it >= begin; it--)
                        oit->net_Relcase(work[it]);
            }
            if (budget_ms > 0.f)
            {
                s_walk_ms = s_walk_ms * 0.8f + kt_step.GetElapsed_sec() * 1000.f * 0.2f;
                kt_step.Start();
            }
            // kt (#771): -kt_destroy_parts - the time of each part (KtDestroyParts)
            auto kt_lap = [&](float& to)
            {
                if (!kt_parts) return;
                to += kt_part.GetElapsed_sec() * 1000.f;
                kt_part.Start();
            };
            kt_lap(kp.relcase);

            for (int it = end - 1; it >= begin; it--)
            {
                auto obj = work[it];

                if (Sound)
                    Sound->object_relcase(obj);
                kt_lap(kp.sound);

                auto It = m_relcase_callbacks.begin();
                auto Ite = m_relcase_callbacks.end();
                for (; It != Ite; ++It)
                {
                    VERIFY(*(*It).m_ID == (It - m_relcase_callbacks.begin()));
                    (*It).m_Callback(obj);
                }
                kt_lap(kp.callbacks);

                if (g_hud)
                    g_hud->net_Relcase(obj);
                kt_lap(kp.hud);

#ifdef DEBUG
                if (debug_destroy)
                    Msg("Destroying object[%x][%x] [%d][%s] frame[%d]", fast_dynamic_cast<void*>(obj), obj, obj->ID(), *obj->cName(), Device.dwFrame);
#endif // DEBUG

                const shared_str kt_section = kt_parts ? obj->cNameSect() : shared_str();
                obj->net_Destroy();
                float kt_one = 0.f;
                if (kt_parts)
                {
                    kt_one = kt_part.GetElapsed_sec() * 1000.f;
                    kp.net_destroy += kt_one;
                    kt_part.Start();
                }
                Destroy(obj);
                if (kt_parts)
                {
                    const float freed = kt_part.GetElapsed_sec() * 1000.f;
                    kp.free += freed;
                    KtSectionCost& c = s_kt_destroy_sections[kt_section];
                    ++c.n;
                    c.ms += kt_one + freed;
                    kt_part.Start();
                }
            }
            if (budget_ms > 0.f)
                s_obj_ms = s_obj_ms * 0.8f + kt_step.GetElapsed_sec() * 1000.f / float(end - begin) * 0.2f;
            end = begin;
        }
    }
    // kt (#771): a burst of departures is over once the queue is empty - its parts go to the log
    if (g_kt_destroy_parts.on && g_kt_destroy_parts.n && destroy_queue.empty() && force_destroy_queue.empty())
        kt_destroy_parts_flush(true);
}

bool CObjectList::kt_destroy_now(CObject* O)
{
	// kt (#771): with -kt_destroy_per_frame an object may wait in the queue for some frames; if its id comes online
	// again meanwhile, the old one goes first, as it would have without the cap
	for (Objects* q : {&destroy_queue, &force_destroy_queue})
	{
		auto it = std::find(q->begin(), q->end(), O);
		if (it == q->end())
			continue;
		q->erase(it);
		Objects one;
		one.push_back(O);
		ProcessDestroyQueueImpl(one);
		return true;
	}
	return false;
}

void CObjectList::net_Register(CObject* O)
{
	R_ASSERT(O);
	R_ASSERT(O->ID() < 0xffff);

	map_NETID[O->ID()] = O;


	//. map_NETID.insert(mk_pair(O->ID(),O));
	//Msg ("-------------------------------- Register: %s",O->cName());
}

void CObjectList::net_Unregister(CObject* O)
{
	//R_ASSERT (O->ID() < 0xffff);
	if (O->ID() < 0xffff) //demo_spectator can have 0xffff
	{
		// kt (Anomaly, Monolith, #383): the slot of the id may already name a newer object of the same id (spawned
		// while this one waited in the destroy queue). Clearing it then left the newer one unknown to every event
		// of the server - its reject and destroy found nobody, and an item so lost stayed on its owner until the
		// owner's destroy failed in CAttachmentOwner::net_Destroy. Only this object's own slot is cleared.
		if (map_NETID[O->ID()] == O)
			map_NETID[O->ID()] = NULL;
		else if (map_NETID[O->ID()])
		{
			static u32 kt_kept = 0;
			const u32 n = ++kt_kept;
			if ((n & (n - 1)) == 0)
				Msg("* [kt] destroyed [%s] id %d: its id names another object on the client [%s], kept (%u so far, #383)",
				    *O->cName(), O->ID(), *map_NETID[O->ID()]->cName(), n);
		}
	}
	/*
	 xr_map<u32,CObject*>::iterator it = map_NETID.find(O->ID());
	 if ((it!=map_NETID.end()) && (it->second == O)) {
	 // Msg ("-------------------------------- Unregster: %s",O->cName());
	 map_NETID.erase(it);
	 }
	 */
}

int g_Dump_Export_Obj = 0;

u32 CObjectList::net_Export(NET_Packet* _Packet, u32 start, u32 max_object_size)
{
	if (g_Dump_Export_Obj) Msg("---- net_export --- ");

	NET_Packet& Packet = *_Packet;
	u32 position;
	for (; start < objects_active.size() + objects_sleeping.size(); start++)
	{
		CObject* P = (start < objects_active.size())
			             ? objects_active[start]
			             : objects_sleeping[start - objects_active.size()];
		if (P->net_Relevant() && !P->getDestroy())
		{
			Packet.w_u16(u16(P->ID()));
			Packet.w_chunk_open8(position);
			//Msg ("cl_export: %d '%s'",P->ID(),*P->cName());
			P->net_Export(Packet);

#ifdef DEBUG
            u32 size = u32(Packet.w_tell() - position) - sizeof(u8);
            if (size >= 256)
            {
                Debug.fatal(DEBUG_INFO, "Object [%s][%d] exceed network-data limit\n size=%d, Pend=%d, Pstart=%d",
                            *P->cName(), P->ID(), size, Packet.w_tell(), position);
            }
#endif
			if (g_Dump_Export_Obj)
			{
				u32 size = u32(Packet.w_tell() - position) - sizeof(u8);
				Msg("* %s : %d", *(P->cNameSect()), size);
			}
			Packet.w_chunk_close8(position);
			// if (0==(--count))
			// break;
			if (max_object_size >= (NET_PacketSizeLimit - Packet.w_tell()))
				break;
		}
	}
	if (g_Dump_Export_Obj) Msg("------------------- ");
	return start + 1;
}

int g_Dump_Import_Obj = 0;

void CObjectList::net_Import(NET_Packet* Packet)
{
	if (g_Dump_Import_Obj) Msg("---- net_import --- ");

	while (!Packet->r_eof())
	{
		u16 ID;
		Packet->r_u16(ID);
		u8 size;
		Packet->r_u8(size);
		CObject* P = net_Find(ID);
		if (P)
		{
			u32 rsize = Packet->r_tell();

			P->net_Import(*Packet);

			if (g_Dump_Import_Obj) Msg("* %s : %d - %d", *(P->cNameSect()), size, Packet->r_tell() - rsize);
		}
		else Packet->r_advance(size);
	}

	if (g_Dump_Import_Obj) Msg("------------------- ");
}

/*
CObject* CObjectList::net_Find(u16 ID)
{

xr_map<u32,CObject*>::iterator it = map_NETID.find(ID);
return (it==map_NETID.end())?0:it->second;
}
*/
void CObjectList::Load()
{
	R_ASSERT(/*map_NETID.empty() &&*/ objects_active.empty() && force_destroy_queue.empty() && destroy_queue.empty() && objects_sleeping.empty());
}

void CObjectList::ClearProcessDestroyQueueFromDevice()
{
    auto Callback = xr_make_delegate(this, &CObjectList::ProcessDestroyQueue);
    xrCriticalSectionGuard guard(&Device.seqParallelBeforRenderCS);
    Device.seqParallelBeforRender.erase(
        std::remove(
            Device.seqParallelBeforRender.begin(),
            Device.seqParallelBeforRender.end(),
            Callback
        ), Device.seqParallelBeforRender.end()
    );
}

void CObjectList::Unload()
{
    ClearProcessDestroyQueueFromDevice();
    ProcessDestroyQueueImpl(force_destroy_queue);
    ProcessDestroyQueueImpl(destroy_queue);

	if (objects_sleeping.size() || objects_active.size())
		Msg("! objects-leaked: %d", objects_sleeping.size() + objects_active.size());

	// Destroy objects
	kt_unloading = true;
	while (objects_sleeping.size())
	{
		CObject* O = objects_sleeping.back();
		Msg("! [%x] s[%4d]-[%s]-[%s]", O, O->ID(), *O->cNameSect(), *O->cName());
		O->setDestroy(true);

#ifdef DEBUG
        if (debug_destroy)
            Msg("Destroying object [%d][%s]", O->ID(), *O->cName());
#endif
		O->net_Destroy();
		Destroy(O);
	}
	while (objects_active.size())
	{
		CObject* O = objects_active.back();
		Msg("! [%x] a[%4d]-[%s]-[%s]", O, O->ID(), *O->cNameSect(), *O->cName());
		O->setDestroy(true);

#ifdef DEBUG
        if (debug_destroy)
            Msg("Destroying object [%d][%s]", O->ID(), *O->cName());
#endif
		O->net_Destroy();
		Destroy(O);
	}

    // Clear the destroy_queues from dangling pointers
    force_destroy_queue.clear();
    destroy_queue.clear();
    kt_unloading = false;
}

CObject* CObjectList::Create(LPCSTR name)
{
	CObject* O = g_pGamePersistent->ObjectPool.create(name);
	// Msg("CObjectList::Create [%x]%s", O, name);

    if (O)
	    objects_sleeping.push_back(O);

	return O;
}

void CObjectList::Destroy(CObject* O)
{
	if (0 == O) return;
	net_Unregister(O);

    Objects& crows1 = m_crows[1];
    Objects::iterator _i1 = std::find(crows1.begin(), crows1.end(), O);
    if (_i1 != crows1.end())
    {
        crows1.erase_fast(_i1);
    }

	Objects& crows = m_crows[0];
	Objects::iterator _i0 = std::find(crows.begin(), crows.end(), O);
	if (_i0 != crows.end())
	{
		crows.erase_fast(_i0);
		VERIFY(std::find(crows.begin(), crows.end(), O) == crows.end());
	}

	// active/inactive
	Objects::iterator _i = std::find(objects_active.begin(), objects_active.end(), O);
	if (_i != objects_active.end())
	{
		objects_active.erase(_i);
		VERIFY(std::find(objects_active.begin(), objects_active.end(), O) == objects_active.end());
		VERIFY(
			std::find(
				objects_sleeping.begin(),
				objects_sleeping.end(),
				O
			) == objects_sleeping.end()
		);
	}
	else
	{
		Objects::iterator _ii = std::find(objects_sleeping.begin(), objects_sleeping.end(), O);
		if (_ii != objects_sleeping.end())
		{
			objects_sleeping.erase(_ii);
			VERIFY(std::find(objects_sleeping.begin(), objects_sleeping.end(), O) == objects_sleeping.end());
		}
		else
			FATAL("! Unregistered object being destroyed");
	}

	g_pGamePersistent->ObjectPool.destroy(O);
}

void CObjectList::relcase_register(RELCASE_CALLBACK cb, int* ID)
{
#ifdef DEBUG
    RELCASE_CALLBACK_VEC::iterator It = std::find(m_relcase_callbacks.begin(),
                                        m_relcase_callbacks.end(),
                                        cb);
    VERIFY(It == m_relcase_callbacks.end());
#endif
	*ID = m_relcase_callbacks.size();
	m_relcase_callbacks.push_back(SRelcasePair(ID, cb));
}

void CObjectList::relcase_unregister(int* ID)
{
	VERIFY(m_relcase_callbacks[*ID].m_ID == ID);
	m_relcase_callbacks[*ID] = m_relcase_callbacks.back();
	*m_relcase_callbacks.back().m_ID = *ID;
	m_relcase_callbacks.pop_back();
}

void CObjectList::relcase_visual_register(RELCASE_CALLBACK cb, int* ID)
{
    *ID = m_relcase_visual_callbacks.size();
    m_relcase_visual_callbacks.push_back(SRelcasePair(ID, cb));
}

void CObjectList::relcase_visual_unregister(int* ID)
{
    VERIFY(m_relcase_visual_callbacks[*ID].m_ID == ID);
    m_relcase_visual_callbacks[*ID] = m_relcase_visual_callbacks.back();
    *m_relcase_visual_callbacks.back().m_ID = *ID;
    m_relcase_visual_callbacks.pop_back();
}

void CObjectList::relcase_visual_invoke(CObject* obj)
{
    auto It = m_relcase_visual_callbacks.begin();
    auto Ite = m_relcase_visual_callbacks.end();
    for (; It != Ite; ++It)
    {
        VERIFY(*(*It).m_ID == (It - m_relcase_visual_callbacks.begin()));
        (*It).m_Callback(obj);
    }
}

void CObjectList::dump_list(Objects& v, LPCSTR reason)
{
	Objects::iterator it = v.begin();
	Objects::iterator it_e = v.end();
#ifdef DEBUG
    Msg("----------------dump_list [%s]", reason);
    for (; it != it_e; ++it)
        Msg("%x - name [%s] ID[%d] parent[%s] getDestroy()=[%s]",
            (*it),
            (*it)->cName().c_str(),
            (*it)->ID(),
            ((*it)->H_Parent()) ? (*it)->H_Parent()->cName().c_str() : "",
            ((*it)->getDestroy()) ? "yes" : "no");
#endif // #ifdef DEBUG
}

bool CObjectList::dump_all_objects()
{
    dump_list(force_destroy_queue, "force_destroy_queue");
    dump_list(destroy_queue, "destroy_queue");
	dump_list(objects_active, "objects_active");
	dump_list(objects_sleeping, "objects_sleeping");
	dump_list(m_crows[0], "m_crows[0]");
	dump_list(m_crows[1], "m_crows[1]");
	return false;
}

void CObjectList::register_object_to_destroy(CObject* object_to_destroy)
{
#ifdef DEBUG
	VERIFY(!registered_object_to_destroy(object_to_destroy));
#endif

    if (object_to_destroy->getForceDestroy())
        force_destroy_queue.push_back(object_to_destroy);
    else
	    destroy_queue.push_back(object_to_destroy);

	// kt [perf] #979: an object nobody holds has no children to look for - the walk below goes over every object
	// of the level (5 000 on Jupiter), and a base leaving online destroys thousands of things in one frame:
	// events 60-130 ms a frame (GAMMA copy 16.12, jup945)
	if (!may_hold_children(object_to_destroy))
		return;

	// kt (#383): the children are gathered first - letting one go (g_kt_orphan_child) moves objects between
	// objects_active and objects_sleeping, which the loops of the game walked here
	Objects kt_children;
	for (CObject* O : objects_active)
		if (!O->getDestroy() && O->H_Parent() == object_to_destroy)
			kt_children.push_back(O);
	for (CObject* O : objects_sleeping)
		if (!O->getDestroy() && O->H_Parent() == object_to_destroy)
			kt_children.push_back(O);
	for (CObject* O : kt_children)
	{
		if (O->getDestroy() || O->H_Parent() != object_to_destroy)
			continue;
		Msg("setDestroy called, but not-destroyed child found parent[%d] child[%d]", object_to_destroy->ID(),
		    O->ID(), Device.dwFrame);
		if (g_kt_orphan_child && !kt_unloading)
			g_kt_orphan_child(object_to_destroy, O);
		O->setDestroy(TRUE);
	}
}

// kt [perf] #979 (Anomaly/GAMMA/Monolith): register_object_to_destroy looked for the children of every destroyed object
// by walking all objects of the level - O(destroyed x objects) a frame. Most destroyed objects are things nobody holds:
// the set of every object's parent, gathered from the same two lists only when a parent was set since the last time
// (kt_parent_gen; objects are made without a parent - IGame_ObjectPool::create is a new instance each time),
// answers that at once. A parent let go leaves its pointer in the set until the next
// gathering - the set only ever holds more than the parents, never less, so no child is missed (then the walk runs, as
// upstream). -kt_destroy_scan 0 - the walk for every object, as upstream (A/B); -kt_debug - a line a second.
u32 CObjectList::kt_parent_gen = 0;

bool CObjectList::may_hold_children(const CObject* O)
{
	static int on = -1;
	static bool tell = false;
	if (on < 0)
	{
		on = 1;
		if (LPCSTR k = strstr(Core.Params, "-kt_destroy_scan "))
			on = atoi(k + 17) ? 1 : 0;
		tell = kt::param("-kt_debug");
		if (tell || !on)
			Msg("* [kt destroy] the children of a destroyed object are looked for %s (#979)",
			    on ? "only if it holds any" : "over all objects, as upstream");
	}
	if (!on)
		return true;
	if (kt_parents_gen != kt_parent_gen)
	{
		kt_parents.clear();
		for (const CObject* C : objects_active)
			if (C->H_Parent())
				kt_parents.push_back(C->H_Parent());
		for (const CObject* C : objects_sleeping)
			if (C->H_Parent())
				kt_parents.push_back(C->H_Parent());
		std::sort(kt_parents.begin(), kt_parents.end());
		kt_parents.erase(std::unique(kt_parents.begin(), kt_parents.end()), kt_parents.end());
		kt_parents_gen = kt_parent_gen;
		static u32 gathered = 0;
		++gathered;
		if (tell)
		{
			static u32 n = 0, last_ms = 0;
			++n;
			const u32 now = Device.dwTimeGlobal;
			if (now - last_ms >= 1000)
			{
				Msg("* [kt destroy] the set of parents gathered %u times in a second (%u in all, %u parents now, #979)",
				    n, gathered, (u32)kt_parents.size());
				n = 0;
				last_ms = now;
			}
		}
	}
	const bool held = std::binary_search(kt_parents.begin(), kt_parents.end(), O);
	if (tell)
	{
		static u32 n = 0, walked = 0, last_ms = 0;
		++n;
		walked += held ? 1 : 0;
		const u32 now = Device.dwTimeGlobal;
		if (now - last_ms >= 1000)
		{
			Msg("* [kt destroy] %u objects destroyed in a second, all objects walked for %u of them (#979)", n, walked);
			n = walked = 0;
			last_ms = now;
		}
	}
	return held;
}

#ifdef DEBUG
bool CObjectList::registered_object_to_destroy(const CObject* object_to_destroy) const
{
    return (
               std::find(
                   destroy_queue.begin(),
                   destroy_queue.end(),
                   object_to_destroy
               ) !=
               destroy_queue.end()
           );
}
#endif // DEBUG
