#include "pch_script.h"
#include "xrEngine/FDemoRecord.h"
#include "xrEngine/FDemoPlay.h"
#include "xrEngine/Environment.h"
#include "xrEngine/IGame_Persistent.h"
#include "ParticlesObject.h"
#include "Level.h"
#include "kt_priority_game.h" // kt (#772 steps 3-4)
#include "HUDManager.h"
#include "xrServer.h"
#include "NET_Queue.h"
#include "game_cl_base.h"
#include "entity_alive.h"
#include "ai_space.h"
#include "ai_debug.h"
#include "ShootingObject.h"
#include "GameTaskManager.h"
#include "Level_Bullet_Manager.h"
#include "script_process.h"
#include "script_engine.h"
#include "script_engine_space.h"
#include "team_base_zone.h"
#include "infoportion.h"
#include "patrol_path_storage.h"
#include "date_time.h"
#include "space_restriction_manager.h"
#include "seniority_hierarchy_holder.h"
#include "space_restrictor.h"
#include "client_spawn_manager.h"
#include "autosave_manager.h"
#include "ClimableObject.h"
#include "level_graph.h"
#include "ai_object_location.h"
#include "game_graph.h"
#include "game_level_cross_table.h"
#include <queue>
#include <unordered_map>
#include "mt_config.h"
#include "phcommander.h"
#include "map_manager.h"
#include "xrEngine/CameraManager.h"
#include "level_sounds.h"
#include "car.h"
#include "trade_parameters.h"
#include "game_cl_base_weapon_usage_statistic.h"
#include "MainMenu.h"
#include "xrEngine/XR_IOConsole.h"
#include "actor.h"
#include "player_hud.h"
#include "UI/UIGameTutorial.h"
#include "file_transfer.h"
#include "message_filter.h"
#include "demoplay_control.h"
#include "demoinfo.h"
#include "CustomDetector.h"
#include "xrPhysics/IPHWorld.h"
#include "xrPhysics/console_vars.h"
#include "../xrEngine/device.h"

#include "UIGameCustom.h"
#include "ui/UIPdaWnd.h"
#include "UICursor.h"
#include "debug_renderer.h"
#include "LevelDebugScript.h"
#include "script_attachment_manager.h"
#include "script_light_inline.h"

#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "Inventory.h" // kt (#383)
#include "inventory_item.h"
#include "attachment_owner.h"

#ifdef DEBUG
#include "level_debug.h"
#include "ai/stalker/ai_stalker.h"
#include "PhysicObject.h"
#include "PHDebug.h"
#include "debug_text_tree.h"
#endif
extern ENGINE_API bool g_dedicated_server;
extern ENGINE_API BOOL	g_bootComplete;
extern CUISequencer* g_tutorial;
extern CUISequencer* g_tutorial2;

float g_cl_lvInterp = 0.1;
u32 lvInterpSteps = 0;

#ifdef SPAWN_ANTIFREEZE
BOOL spawn_antifreeze = TRUE;
BOOL spawn_antifreeze_debug = FALSE;
static HANDLE prefetch_thread_signal;
// set by the prefetch thread when it has left, so the level can wait for it before freeing what it uses
static HANDLE prefetch_thread_done = nullptr;

static void unpausePrefetchThreadSignal()
{
	//if (spawn_antifreeze_debug) Msg("prefetch_thread_signal Set");
	SetEvent(prefetch_thread_signal);
}

static void pausePrefetchThreadSignal()
{
	//if (spawn_antifreeze_debug) Msg("prefetch_thread_signal Reset");
	ResetEvent(prefetch_thread_signal);
}

static void closePrefetchThreadSignal()
{
	if (spawn_antifreeze_debug) Msg("prefetch_thread_signal Close");
	CloseHandle(prefetch_thread_signal);
}

static void createPrefetchThreadSignal()
{
	if (spawn_antifreeze_debug) Msg("prefetch_thread_signal CreateEvent");
	prefetch_thread_signal = CreateEvent(nullptr, TRUE, FALSE, nullptr);
}

struct spawn_and_prefetch_events
{
	NET_Queue_Event* spawn_events = nullptr;
    spawn_events_data_map* spawn_events_data = nullptr;
    prefetch_event_queue* prefetch_events = nullptr;
    models_set* prefetched_models = nullptr;
    bool* closeSignal = nullptr;
    xrSRWLock* prefetch_lock = nullptr;
};

u16	GetSpawnInfo(NET_Packet& P, u16& parent_id, shared_str& section)
{
    u16 dummy16, id;
    P.r_begin(dummy16);

    shared_str s_name;
    P.r_stringZ(s_name);
    section = s_name;

    string256 temp;
    P.r_stringZ(temp);

    u8 temp_gt, s_RP;
    Fvector o_Position, o_Angle;
    u16 RespawnTime;
    P.r_u8(temp_gt/*s_gameid*/);
    P.r_u8(s_RP);
    P.r_vec3(o_Position);
    P.r_vec3(o_Angle);
    P.r_u16(RespawnTime);
    P.r_u16(id);
    P.r_u16(parent_id);

    P.r_pos = 0;
    return id;
}
#endif
//-AVO

// Define a helper struct to hold the heavy data
struct ProcessNetPacket : public intrusive_base_nonatomic
{
    NET_Packet P;
};

struct ProcessGameEventsData : ProcessNetPacket
{
    prefetch_event E;
    NET_Packet PRespond;
};

namespace crash_saving {
    extern void(*save_impl)();
    static bool g_isSaving = false;
    int saveCountMax = 10;

    void _save_impl()
    {
        if (g_isSaving) return;
        if (saveCountMax <= 0) return;

        int saveCount = -1;
        g_isSaving = true;
        auto data = make_intrusive<ProcessNetPacket>();
        NET_Packet& net_packet = data->P;
        net_packet.w_begin(M_SAVE_GAME);

        xr_string path = "fatal_ctd_save_";
        xr_string path_mask(path);
        xr_string path_ext = ".scop";
        path_mask.append("*").append(path_ext);

        FS_FileSet fset_temp;
        FS.file_list(fset_temp, "$game_saves$", FS_ListFiles | FS_RootOnly, path_mask.c_str());

        xr_vector<FS_File> fset;
        for (auto& file : fset_temp)
        {
            fset.push_back(file);
        }
        struct {
            bool operator()(FS_File& a, FS_File& b) {
                return a.time_write > b.time_write;
            }
        } sortFilesDesc;
        std::sort(fset.begin(), fset.end(), sortFilesDesc);

        //Msg("save mask %s", path_mask.c_str());

        for (auto& file : fset)
        {
            string128 name;
            xr_strcpy(name, sizeof(name), file.name.c_str());
            xr_string name_string(name);
            name_string.erase(name_string.length() - path_ext.length());

            //Msg("found save file %s, save_name %s", name, name_string.c_str());

            try {
                //Msg("save number %s", name_string.substr(path.length()).c_str());
                int name_count = std::stoi(name_string.substr(path.length()).c_str());
                saveCount = name_count;
                break;
            }
            catch (...) {
                Msg("!error getting save number from %s", name);
            }
        }

        saveCount++;
        if (saveCount >= saveCountMax) {
            saveCount = 0;
        }

        path.append(std::to_string(saveCount));
        net_packet.w_stringZ(path.c_str());
        net_packet.w_u8(1);
        CLevel& level = Level();
        if (&level != nullptr)
        {
            level.Send(net_packet, net_flags(1));
        }

    }
}

CLevel::CLevel() :
    IPureClient(Device.GetTimerGlobal())
#ifdef PROFILE_CRITICAL_SECTIONS
    , DemoCS(MUTEX_PROFILE_ID(DemoCS))
#endif
{
    PROF_EVENT("CLevel::CLevel", PROF_CAT(Scene));
    g_bDebugEvents = Core.ParamsData.test(ECoreParams::debug_ge);
    game_events = xr_new<NET_Queue_Event>();

    eChangeRP = Engine.Event.Handler_Attach("LEVEL:ChangeRP", this);
    eDemoPlay = Engine.Event.Handler_Attach("LEVEL:PlayDEMO", this);
    eChangeTrack = Engine.Event.Handler_Attach("LEVEL:PlayMusic", this);
    eEnvironment = Engine.Event.Handler_Attach("LEVEL:Environment", this);
    eEntitySpawn = Engine.Event.Handler_Attach("LEVEL:spawn", this);
    m_pBulletManager = xr_new<CBulletManager>();
    if (!g_dedicated_server)
    {
        m_map_manager = xr_new<CMapManager>();
        m_game_task_manager = xr_new<CGameTaskManager>();
    }
    m_dwDeltaUpdate = u32(fixed_step * 1000);
    m_seniority_hierarchy_holder = xr_new<CSeniorityHierarchyHolder>();
    if (!g_dedicated_server)
    {
        m_level_sound_manager = xr_new<CLevelSoundManager>();
        m_space_restriction_manager = xr_new<CSpaceRestrictionManager>();
        m_client_spawn_manager = xr_new<CClientSpawnManager>();
        m_autosave_manager = xr_new<CAutosaveManager>();
        m_debug_renderer = xr_new<CDebugRenderer>();
#ifdef DEBUG
        m_level_debug = xr_new<CLevelDebug>();
#endif
    }
    m_ph_commander = xr_new<CPHCommander>();
    m_ph_commander_scripts = xr_new<CPHCommander>();
    pObjects4CrPr.clear();
    pActors4CrPr.clear();
    g_player_hud = xr_new<player_hud>();
    g_player_hud->load_default();

#ifdef SPAWN_ANTIFREEZE
    spawn_events = xr_new<NET_Queue_Event>();
    spawn_events_data = xr_new<spawn_events_data_map>();
    prefetch_events = xr_new<prefetch_event_queue>();
    prefetched_models = xr_new<models_set>();
    auto events = new spawn_and_prefetch_events({ spawn_events, spawn_events_data, prefetch_events, prefetched_models, &closeSignal, &prefetch_lock });
    createPrefetchThreadSignal();
    if (!prefetch_thread_done)
        prefetch_thread_done = CreateEvent(nullptr, TRUE, FALSE, nullptr);
    ResetEvent(prefetch_thread_done);
    thread_spawn(ProcessPrefetchEvents, "Pre-Spawn Prefetcher Thread", 0, events);
    Msg("CLevel::CLevel() Spawn Antifreeze initialized");
#endif

    Msg("%s", Core.Params);
    //crash_saving::save_impl = crash_saving::_save_impl; // CLevel ready, we can save now
}

extern CAI_Space* g_ai_space;

void script_anim_flush(bool run); // kt (#539): script_entity.cpp - script animation ends deferred from the bones task

CLevel::~CLevel()
{
    PROF_EVENT("CLevel::~CLevel", PROF_CAT(Scene));
    script_anim_flush(false); // kt (#539): the IDs of this level's objects, not to be found in the next one
    // seamless world (kt): the collision model built aside calls this level's Load_GameSpecific_CFORM and
    // reads the materials; it must be done before anything of the level goes (#715: pure virtual call
    // in CDB::MODEL::build_arrays when a save was loaded while a neighbour's model was being built)
    kt_stream_stop();
    //crash_saving::save_impl = nullptr; // CLevel not available, disable crash save
    xr_delete(g_player_hud);
    delete_data(m_script_attachments);
    delete_data(hud_zones_list);
    hud_zones_list = nullptr;
    Msg("- Destroying level");
    Engine.Event.Handler_Detach(eEntitySpawn, this);
    Engine.Event.Handler_Detach(eEnvironment, this);
    Engine.Event.Handler_Detach(eChangeTrack, this);
    Engine.Event.Handler_Detach(eDemoPlay, this);
    Engine.Event.Handler_Detach(eChangeRP, this);
    if (physics_world())
    {
        destroy_physics_world();
        xr_delete(m_ph_commander_physics_worldstep);
    }
    // destroy PSs
    for (POIt p_it = m_StaticParticles.begin(); m_StaticParticles.end() != p_it; ++p_it)
        Particles::Details::Destroy(*p_it);
    m_StaticParticles.clear();
    // Unload sounds
    // unload prefetched sounds
    sound_registry.clear();
    // unload static sounds
    for (u32 i = 0; i < static_Sounds.size(); ++i)
    {
        static_Sounds[i]->destroy();
        xr_delete(static_Sounds[i]);
    }
    static_Sounds.clear();
    xr_delete(m_level_sound_manager);
    xr_delete(m_space_restriction_manager);
    xr_delete(m_seniority_hierarchy_holder);
    xr_delete(m_client_spawn_manager);
    xr_delete(m_autosave_manager);
    xr_delete(m_debug_renderer);
    delete_data(m_debug_render_queue);
    delete_data(m_debug_render_queue_immediate);
    if (!g_dedicated_server)
        ai().script_engine().remove_script_process(ScriptEngine::eScriptProcessorLevel);
    xr_delete(game);
    xr_delete(game_events);

#ifdef SPAWN_ANTIFREEZE
    // The prefetch thread loads models and writes to these queues. Stop it and wait until it has left
    // before freeing them: it used to go on loading models while the level and the model pool were
    // torn down, which corrupted the heap on a quit shortly after a load.
    closeSignal = true; // signal ProcessPrefetchEvents thread to exit
    unpausePrefetchThreadSignal();
    if (prefetch_thread_done && WaitForSingleObject(prefetch_thread_done, 60000) != WAIT_OBJECT_0)
        Msg("! the model prefetch thread did not stop within a minute");
    xr_delete(spawn_events);
    xr_delete(spawn_events_data);
    xr_delete(prefetch_events);
    xr_delete(prefetched_models);
#endif

    xr_delete(m_pBulletManager);
    xr_delete(pStatGraphR);
    xr_delete(pStatGraphS);
    xr_delete(m_ph_commander);
    xr_delete(m_ph_commander_scripts);
    pObjects4CrPr.clear();
    pActors4CrPr.clear();
    ai().unload();
#ifdef DEBUG
    xr_delete(m_level_debug);
#endif
    xr_delete(m_map_manager);
    delete_data(m_game_task_manager);
    // here we clean default trade params
    // because they should be new for each saved/loaded game
    // and I didn't find better place to put this code in
    // XXX nitrocaster: find better place for this clean()
    CTradeParameters::clean();
    if (g_tutorial && g_tutorial->m_pStoredInputReceiver == this)
        g_tutorial->m_pStoredInputReceiver = nullptr;
    if (g_tutorial2 && g_tutorial2->m_pStoredInputReceiver == this)
        g_tutorial2->m_pStoredInputReceiver = nullptr;
    if (IsDemoPlay())
    {
        StopPlayDemo();
        if (m_reader)
        {
            FS.r_close(m_reader);
            m_reader = nullptr;
        }
    }
    xr_delete(m_msg_filter);
    xr_delete(m_demoplay_control);
    xr_delete(m_demo_info);
    if (IsDemoSave())
    {
        StopSaveDemo();
    }
    deinit_compression();
}

shared_str CLevel::name() const
{
    return map_data.m_name;
}

void CLevel::GetLevelInfo(CServerInfo* si)
{
    if (Server && game)
    {
        Server->GetServerInfo(si);
    }
}

void CLevel::PrefetchSound(LPCSTR name)
{
    // preprocess sound name
    string_path tmp;
    xr_strcpy(tmp, name);
    xr_strlwr(tmp);
    if (strext(tmp))
        *strext(tmp) = 0;
    shared_str snd_name = tmp;
    // find in registry
    SoundRegistryMapIt it = sound_registry.find(snd_name);
    // if find failed - preload sound
    if (it == sound_registry.end())
        sound_registry[snd_name].create(snd_name.c_str(), st_Effect, sg_SourceType);
}

// Game interface ////////////////////////////////////////////////////
int CLevel::get_RPID(LPCSTR /**name/**/)
{
    /*
    // Gain access to string
    LPCSTR	params = pLevel->r_string("respawn_point",name);
    if (0==params)	return -1;

    // Read data
    Fvector4	pos;
    int			team;
    sscanf		(params,"%f,%f,%f,%d,%f",&pos.x,&pos.y,&pos.z,&team,&pos.w); pos.y += 0.1f;

    // Search respawn point
    svector<Fvector4,maxRP>	&rp = Level().get_team(team).RespawnPoints;
    for (int i=0; i<(int)(rp.size()); ++i)
    if (pos.similar(rp[i],EPS_L))	return i;
    */
    return -1;
}

bool g_bDebugEvents = false;

void CLevel::cl_Process_Event(u16 dest, u16 type, NET_Packet& P)
{
    // Msg("--- event[%d] for [%d]",type,dest);
    CObject* O = Objects.net_Find(dest);
    if (0 == O)
    {
#ifdef DEBUG
        Msg("* WARNING: c_EVENT[%d] to [%d]: unknown dest", type, dest);
#endif
        return;
    }
    CGameObject* GO = smart_cast<CGameObject*>(O);
    if (!GO)
    {
#ifndef MASTER_GOLD
        Msg("! ERROR: c_EVENT[%d] : non-game-object", dest);
#endif
        return;
    }
    if (type != GE_DESTROY_REJECT)
    {
        if (type == GE_DESTROY)
        {
            Game().OnDestroy(GO);
        }
        GO->OnEvent(P, type);
    }
    else
    {
        // handle GE_DESTROY_REJECT here
        u32 pos = P.r_tell();
        u16 id = P.r_u16();
        P.r_seek(pos);
        bool ok = true;
        CObject* D = Objects.net_Find(id);
        if (0 == D)
        {
#ifndef MASTER_GOLD
            Msg("! ERROR: c_EVENT[%d] : unknown dest", id);
#endif
            ok = false;
        }
        CGameObject* GD = smart_cast<CGameObject*>(D);
        if (!GD)
        {
#ifndef MASTER_GOLD
            Msg("! ERROR: c_EVENT[%d] : non-game-object", id);
#endif
            ok = false;
        }
        GO->OnEvent(P, GE_OWNERSHIP_REJECT);
        if (ok)
        {
            Game().OnDestroy(GD);
            GD->OnEvent(P, GE_DESTROY);
        }
    }
}

//AVO: used by SPAWN_ANTIFREEZE (by alpet, edited by demonized)
#ifdef SPAWN_ANTIFREEZE
bool CLevel::PostponedSpawnFind(u16 id, const NET_Event& E) const
{
    auto data = make_intrusive<ProcessNetPacket>();
    NET_Packet& P = data->P;
    E.implication(P);
    return PostponedSpawnFind(id, P);
}

bool CLevel::PostponedSpawnFind(u16 id, NET_Packet& P) const
{
    u16 parent_id;
    shared_str section;
    return id == GetSpawnInfo(P, parent_id, section);
}

bool CLevel::PostponedSpawn(u16 id)
{
    PROF_EVENT("ProcessGameEvents PostponedSpawn", PROF_CAT(GameLogic));

    xrSRWLockGuard g(prefetch_lock, true);
    auto queue = prefetch_events;
    auto it = std::find_if(queue->begin(), queue->end(), [id, this](prefetch_event& E) { return PostponedSpawnFind(id, E.p); });

    auto& queue2 = spawn_events->queue;
    auto it2 = std::find_if(queue2.begin(), queue2.end(), [id, this](const NET_Event& E) { return PostponedSpawnFind(id, E); });
    return it != queue->end() || it2 != queue2.end();
}

int CLevel::GetSpawnEventPriority(const NET_Event& e) const
{
    if (e.ID == M_EVENT)
        return 0;

    if (e.ID == M_SPAWN) {
        auto data = make_intrusive<ProcessNetPacket>();
        NET_Packet& P = data->P;
        e.implication(P);

        u16 parent_id = 0;
        shared_str section;
        GetSpawnInfo(P, parent_id, section);
        if (parent_id < 0xFFFF)
            return 1;

        return 2;
    }

    return 0;
}

bool CLevel::SpawnEventCompare(const NET_Event& a, const NET_Event& b) const
{
    return GetSpawnEventPriority(a) > GetSpawnEventPriority(b);
}

// demonized: If called manually, be aware of ProcessPrefetchEvents thread, which may modify spawn_events queue at the same time, maybe fix later
void CLevel::SortSpawnEventsQueue()
{
    xrSRWLockGuard g(prefetch_lock);
    auto& queue = spawn_events->queue;
    std::stable_sort(queue.begin(), queue.end(), [this](const NET_Event& a, const NET_Event& b) { return SpawnEventCompare(a, b); });
}

void CLevel::ProcessPrefetchEvents(void* args)
{
    auto events = reinterpret_cast<spawn_and_prefetch_events*>(args);
    auto spawn_events = events->spawn_events;
    auto spawn_events_data = events->spawn_events_data;
    auto prefetch_events = events->prefetch_events;
    auto prefetched_models = events->prefetched_models;
    auto closeSignal = events->closeSignal;
    auto prefetch_lock = events->prefetch_lock;

    while (true)
    {
        WaitForSingleObject(prefetch_thread_signal, 200); // wait for prefetch queue event to be signaled; wakes regularly so a close signal is never missed

        if (*closeSignal == true)
        {
            if (spawn_antifreeze_debug) Msg("[ProcessPrefetchEvents] closeSignal received, destroying thread");
            closePrefetchThreadSignal();
            delete events;
            SetEvent(prefetch_thread_done);
            return;
        }

        // kt (#772 step 4, #251): the models of the living in the ring ahead are read here, in the background, before
        // they come online; their textures are then loaded by the main thread from the living's share
        {
            xr_vector<shared_str> kt_ahead;
            if (kt_prio::ahead_take(kt_ahead))
            {
                PROF_EVENT("ProcessPrefetchEvents/kt_ahead");
                for (const shared_str& model : kt_ahead)
                    ::Render->models_PrefetchOne(model.c_str(), false);
                kt_prio::ahead_read(kt_ahead);
            }
        }

        {
            xrSRWLockGuard g(prefetch_lock, true);
            if (prefetch_events->empty())
            {
                if (spawn_antifreeze_debug) Msg("[ProcessPrefetchEvents] called, but prefetch_events queue is empty");
                pausePrefetchThreadSignal();
                continue;
            }
        }

        PROF_EVENT("ProcessPrefetchEvents", PROF_CAT(Streaming))
            prefetch_event_queue saved_prefetch_events;
        {
            xrSRWLockGuard g(prefetch_lock);
            if (spawn_antifreeze_debug) Msg("[ProcessPrefetchEvents] started, queue size %d", prefetch_events->size());
            saved_prefetch_events.swap(*prefetch_events); // move the events to temp queue, so we can continue processing prefetch_events in the main thread
            pausePrefetchThreadSignal();
        }

        for (const auto& E : saved_prefetch_events)
        {
            for (const auto& model : E.models)
            {
                if (*closeSignal)
                    break; // the level is closing, load nothing more
                bool not_prefetched = false;

                // kt (#467, Anomaly): the model pool lets idle models go during a level, so a name prefetched
                // once may be gone again; Prefetch_One itself returns at once when the model is still there
                not_prefetched = true;

                if (not_prefetched)
                {
                    if (spawn_antifreeze_debug) Msg("[ProcessPrefetchEvents] Prefetching model '%s' for spawn event", model.c_str());
                    ::Render->models_PrefetchOne(model.c_str(), false);

                    {
                        xrSRWLockGuard g(prefetch_lock);
                        prefetched_models->insert(model); // add model to prefetched models set to avoid double prefetching
                    }
                }
            }
        }

        if (*closeSignal)
            continue; // back to the top, which sees the close signal (it stays set) and leaves

        {
            xrSRWLockGuard g(prefetch_lock);
            for (auto& E : saved_prefetch_events)
            {
                spawn_events->insert(E.p); // reinsert the event to spawn_events queue for further processing
                spawn_events_data->emplace(E.id, E); // store the prefetch event data for later use in ProcessSpawnEvents
            }

            if (spawn_antifreeze_debug) Msg("[ProcessPrefetchEvents] finished, spawn_events queue size %d", spawn_events->queue.size());
        }
    }
}

// kt (Anomaly, Monolith, #383): the client is told to destroy an owner while a child is still on it - the server's
// reject of the child never reached the client (its id named another object or nobody there, see net_Unregister).
// The engine then set the child to be destroyed after its owner, still attached, and CAttachmentOwner::net_Destroy
// failed (attachment_owner.cpp:52: a stalker of the Marsh and his torch, soak of night v0.0.15). The owner now lets
// the child go as on the server's reject just before a destroy; what the client and the server say of the child is
// told, so that the next time names the path.
static void kt_orphan_child(CObject* parent, CObject* child)
{
	CGameObject* owner = smart_cast<CGameObject*>(parent);
	CInventoryItem* item = child->cast_inventory_item();
	CInventoryOwner* inventory_owner = owner ? owner->cast_inventory_owner() : nullptr;
	CAttachmentOwner* attachment_owner = owner ? owner->cast_attachment_owner() : nullptr;
	const u16 id = child->ID();
	CObject* named = Level().Objects.net_Find(id);
	CSE_ALifeDynamicObject* se = ai().get_alife() ? ai().alife().objects().object(id, true) : nullptr;
	const bool in_inventory = item && inventory_owner && item->m_pInventory == &inventory_owner->inventory() &&
		item->CurrPlace() != eItemPlaceUndefined;
	Msg("! [kt] [%s] id %d is still on [%s] id %d set to be destroyed%s: on the client its id names %s; on the server "
	    "id %d is %s%s%s, parent %d, %s - let go first (#383)",
	    *child->cName(), id, *parent->cName(), parent->ID(),
	    item && attachment_owner && attachment_owner->attached(item) ? ", attached" : "",
	    named == child ? "it" : named ? *named->cName() : "nobody", id, se ? "[" : "nothing",
	    se ? se->name_replace() : "", se ? "]" : "", se ? int(se->ID_Parent) : -1,
	    se ? (se->m_bOnline ? "online" : "offline") : "-");
	if (!owner)
		return;
	if (in_inventory && named == child)
	{
		// as cl_Process_Event hands the server's reject to the owner: the item's id, then "just before destroy"
		NET_Packet P;
		P.write_start();
		P.read_start();
		P.w_u16(id);
		P.w_u8(1);
		owner->OnEvent(P, GE_OWNERSHIP_REJECT);
	}
	else if (in_inventory)
	{
		// the owners' reject handlers find the item by its id, and the id names another object or none:
		// drop this very item, or the owner would drop the other one and keep a pointer to this
		if (CGameObject* game_object = smart_cast<CGameObject*>(child))
			inventory_owner->inventory().DropItem(game_object, true, true);
	}
	if (child->H_Parent() == parent && item && attachment_owner && attachment_owner->attached(item))
		attachment_owner->detach(item); // not in the inventory, or the owner's reject did not take it
	if (child->H_Parent() == parent)
		Msg("! [kt] [%s] id %d stays on [%s] id %d after the reject%s (#383)", *child->cName(), id, *parent->cName(),
		    parent->ID(), item && attachment_owner && attachment_owner->attached(item) ? ", still attached" : ", detached");
}
static struct kt_orphan_child_set
{
	kt_orphan_child_set() { g_kt_orphan_child = kt_orphan_child; }
} kt_orphan_child_set_;

// demonized: If called manually, be aware of ProcessPrefetchEvents thread, which may modify spawn_events queue at the same time, maybe fix later
void CLevel::ProcessSpawnEvents()
{
    PROF_EVENT("ProcessSpawnEvents", PROF_CAT(GameLogic));

    xr_vector<NET_Event> events_to_process;
    spawn_events_data_map spawn_events_data_copy;
	{
		xrSRWLockGuard g(prefetch_lock);
		if (!spawn_events->queue.empty())
		{
			events_to_process.swap(spawn_events->queue);
		}
        if (!spawn_events_data->empty())
        {
            spawn_events_data_copy.swap(*spawn_events_data);
        }
	}

	// the body of one spawn (continue - return)
	auto kt_spawn_one = [&](const NET_Event& E)
	{
		auto data = make_intrusive<ProcessNetPacket>();
		u16 ID, dest, type;
		NET_Packet& P = data->P;
		ID = E.ID;
		dest = E.destination;
		type = E.type;
		E.implication(P);

		u16 parent_id;
		shared_str section;
		u16 obj_id = GetSpawnInfo(P, parent_id, section);

		// Parent left the level while this spawn waited, so the item would drop where the parent stood
		if (parent_id != 0xffff)
		{
			CObject* parent = Objects.net_Find(parent_id);
			if (!parent || parent->getDestroy())
				return;
		}

		// The same object can be queued twice when it went online, offline and online again while
		// its first spawn still waited. A second copy fails in net_Spawn and its clean-up then
		// frees the first copy's data (heap corruption). Wait for a pending destroy, else skip.
		if (obj_id != 0xffff)
		{
			if (CObject* present = Objects.net_Find(obj_id))
			{
				if (present->getDestroy())
				{
					xrSRWLockGuard g(prefetch_lock);
					spawn_events->queue.push_back(E);
					auto waiting = spawn_events_data_copy.find(obj_id);
					if (waiting != spawn_events_data_copy.end() && spawn_events_data->find(obj_id) == spawn_events_data->end())
						spawn_events_data->insert(*waiting);
				}
				else
					Msg("* spawn of [%s][%d] skipped: the object is already on the level", section.c_str(), obj_id);
				return;
			}
		}

		if (spawn_antifreeze_debug) Msg("[ProcessSpawnEvents] spawning section %s, obj_id %d, parent_id %d, event_id %d", section.c_str(), obj_id, parent_id, dest);

        // If the object was in alife, but now its absent, skip it
        auto spawn_data_it = spawn_events_data_copy.find(obj_id);

		// demonized: If item is II_BOLT class - go through anyway
		if (pSettings->line_exist(section.c_str(), "class") && strstr(pSettings->r_string(section.c_str(), "class"), "II_BOLT") != nullptr)
		{
			// demonized: this is a sin, but its an easy way
			goto spawn;
		}

        if (spawn_data_it != spawn_events_data_copy.end())
        {
            const bool had_alife_object = spawn_data_it->second.hasAlifeObject;
            spawn_events_data_copy.erase(spawn_data_it); // kt: what is left goes back with the events left for later
            if (had_alife_object)
            {
                auto obj = ai().alife().objects().object(obj_id);
                if (!obj || !obj->m_bOnline)
                {
                    if (spawn_antifreeze_debug) Msg("![ProcessSpawnEvents] object absent or offline, do not spawn, section %s, obj_id %d, parent_id %d, event_id %d", section.c_str(), obj_id, parent_id, dest);
                    return;
                }
            }
        }        

		// If there is a parent of this object, check if its still in alife
		if (parent_id != 0xffff)
		{
			auto parent_obj = ai().alife().objects().object(parent_id);
			if (!parent_obj || !parent_obj->m_bOnline)
			{
				if (spawn_antifreeze_debug) Msg("![ProcessSpawnEvents] parent object is not in alife, do not spawn, section %s, obj_id %d, parent_id %d, event_id %d", section.c_str(), obj_id, parent_id, dest);
				return;
			}
		}

		// kt (Anomaly, #383): a postponed spawn is an old picture of the server. The ownership and destroy events
		// of its time ran at once and found nothing here; the owner may have gone offline and online again (its
		// items sent anew, the same ids), or the item may have gone to another owner. Spawned from the old picture,
		// the item is a second object of its id or is attached to an owner the server does not give it to: the
		// server's destroy of the owner then takes the owner first and CAttachmentOwner::net_Destroy fails
		// (attachment_owner.cpp:52, a stalker of the Marsh and his torch, night v0.0.15). Such a spawn is left out.
		if (parent_id != 0xffff && ai().get_alife())
		{
			LPCSTR kt_stale = nullptr;
			CObject* kt_here = Objects.net_Find(obj_id);
			CObject* kt_parent = Objects.net_Find(parent_id);
			auto kt_item = ai().alife().objects().object(obj_id, true);
			if (kt_here && !kt_here->getDestroy())
				kt_stale = "its id is already on the client";
			else if (!kt_parent || kt_parent->getDestroy())
				kt_stale = kt_parent ? "its owner is being destroyed" : "its owner is not on the client";
			else if (kt_item && kt_item->ID_Parent != parent_id)
				kt_stale = "the server gave it to another owner";
			if (kt_stale)
			{
				static u32 kt_stale_spawns = 0;
				const u32 n = ++kt_stale_spawns;
				if ((n & (n - 1)) == 0)
					Msg("* [kt spawn] a postponed spawn of [%s] id %d, owner %d, left out: %s (server owner %d; %u so far)",
					    section.c_str(), obj_id, parent_id, kt_stale, kt_item ? int(kt_item->ID_Parent) : -1, n);
				return;
			}
		}
		// kt (Anomaly, Monolith, #383): the same for an object without an owner - a second object of an id alive on the
		// client took the id's slot, and the server's events to the id no longer found the first one. Only the same
		// section: another one means the id was given anew while its old object lingers, and that spawn is the live one
		else if (parent_id == 0xffff && ai().get_alife())
		{
			CObject* kt_here = Objects.net_Find(obj_id);
			if (kt_here && !kt_here->getDestroy() && !xr_strcmp(kt_here->cNameSect().c_str(), section.c_str()))
			{
				static u32 kt_second_spawns = 0;
				const u32 n = ++kt_second_spawns;
				if ((n & (n - 1)) == 0)
					Msg("* [kt spawn] a postponed spawn of [%s] id %d left out: its id is already on the client as [%s] (%u so far)",
					    section.c_str(), obj_id, *kt_here->cName(), n);
				return;
			}
		}

	spawn:
		u16 dummy16;
		P.r_begin(dummy16);
		cl_Process_Spawn(P);
	};

	// kt: with the world keys the objects that come online at once - a neighbour taken in lets its land's
	// objects out of kt_land_absent all in one frame - go a few per frame, by a budget of time
	// (-kt_spawn_budget <ms>, 8 by default; 0 - all at once, as before). The rest wait in the queue.
	CTimer kt_budget_timer;
	kt_budget_timer.Start();
	const float kt_budget = g_kt_chunk.active && !(Device.dwPrecacheFrame && g_kt_chunk.online_at_load > 0.f) ? g_kt_chunk.spawn_budget : 0.f;
	if (!kt_prio::active() || (Device.dwPrecacheFrame && g_kt_chunk.online_at_load > 0.f))
	{
	for (u32 kt_at = 0; kt_at < events_to_process.size(); kt_at++)
	{
		if (kt_budget > 0.f && kt_at > 0 && kt_budget_timer.GetElapsed_sec() * 1000.f > kt_budget)
		{
			g_kt_chunk.busy();
			xrSRWLockGuard g(prefetch_lock);
			auto& queue = spawn_events->queue;
			queue.insert(queue.begin(), events_to_process.begin() + kt_at, events_to_process.end());
			for (auto& kept : spawn_events_data_copy) spawn_events_data->emplace(kept.first, kept.second);
			static u32 kt_deferred = 0;
			const u32 n = ++kt_deferred;
			if ((n & (n - 1)) == 0)
				Msg("* [kt spawn] %u objects went online in %.0f ms, %u wait for the next frame (%u times so far)", kt_at,
				    kt_budget_timer.GetElapsed_sec() * 1000.f, u32(events_to_process.size()) - kt_at, n);
			break;
		}
		kt_spawn_one(events_to_process[kt_at]);
	}
	return;
	}

	// kt (#772 steps 3-4, the priority core): the spawns by collections and key. A head - an object without an owner,
	// or one whose owner is online already - is judged by the budget of its collection; what it owns in this batch goes
	// right after it, with it (the owner's things are its own: a stalker does not stand naked for frames). Heads go by
	// the collections' rank, then by key, the most important first. Pass 1 - each collection by its share, pass 2 - what
	// the frame has left; a collection's first head of the frame always goes (the dearest waits at most a frame), a
	// dearer head than what is left of its collection waits while cheaper ones go (the section's cost, scripts
	// included, kt_prio::cost). Mandatory heads go past the budget. What waits goes back to the queue's front, in order.
	{
		const u32 n = events_to_process.size();
		struct KtOne
		{
			u16 obj, parent;
			shared_str section;
			int tier; // 2 - a spawn without an owner, 1 - with one, 0 - not a spawn
			u32 head; // the index of its head in this batch (itself for a head); u32(-1) - not a spawn
			kt_prio::Verdict v;
		};
		xr_vector<KtOne> ones(n);
		xr_unordered_map<u16, u32> by_obj;
		for (u32 i = 0; i < n; ++i)
		{
			KtOne& one = ones[i];
			one.tier = GetSpawnEventPriority(events_to_process[i]);
			one.head = u32(-1);
			one.obj = one.parent = 0xffff;
			if (events_to_process[i].ID != M_SPAWN)
				continue;
			NET_Packet P;
			events_to_process[i].implication(P);
			one.obj = GetSpawnInfo(P, one.parent, one.section);
			by_obj.emplace(one.obj, i); // two spawns of one id in a batch: the owners look up the first
		}
		for (u32 i = 0; i < n; ++i)
		{
			KtOne& one = ones[i];
			if (events_to_process[i].ID != M_SPAWN)
				continue;
			// the head: up the owners within this batch
			u32 h = i;
			for (int depth = 0; depth < 8; ++depth)
			{
				auto up = by_obj.find(ones[h].parent);
				if (ones[h].parent == 0xffff || up == by_obj.end() || up->second == h)
					break;
				h = up->second;
			}
			one.head = h;
			if (h != i)
				continue;
			// a head is judged by itself, or by its owner already online
			CSE_ALifeDynamicObject* o = ai().get_alife() ? ai().alife().objects().object(one.parent != 0xffff ? one.parent : one.obj, true) : nullptr;
			if (o)
				kt_prio::judge(o, one.v);
			else
			{
				one.v.c = kt_prio::items;
				one.v.key = 0;
				one.v.mandatory = false;
				one.v.hostile = false;
				one.v.metres = 0.f;
			}
		}
		// the heads in order; each followed by its own of this batch in the order they came; then what is no spawn
		xr_vector<u32> heads;
		for (u32 i = 0; i < n; ++i)
			if (ones[i].head == i)
				heads.push_back(i);
		auto rank_of = [](kt_prio::Collection c) {
			for (u32 r = 0; r < kt_prio::count; ++r)
				if (kt_prio::rank[r] == c)
					return r;
			return u32(kt_prio::count);
		};
		std::stable_sort(heads.begin(), heads.end(), [&](u32 a, u32 b) {
			if (ones[a].tier != ones[b].tier)
				return ones[a].tier > ones[b].tier; // owners before things whose owner is online, as the antifreeze did
			const u32 ra = rank_of(ones[a].v.c), rb = rank_of(ones[b].v.c);
			return ra != rb ? ra < rb : ones[a].v.key > ones[b].v.key;
		});
		xr_unordered_map<u32, xr_vector<u32>> own;
		for (u32 i = 0; i < n; ++i)
			if (ones[i].head != u32(-1) && ones[i].head != i)
				own[ones[i].head].push_back(i);

		xr_vector<u32> later; // heads of pass 1 for pass 2
		xr_vector<u32> waiting; // events back to the queue
		xr_set<u16> waiting_ids; // objects that wait: their events wait too
		CTimer frame_timer;
		frame_timer.Start();
		for (int pass = 1; pass <= 2; ++pass)
		{
			const xr_vector<u32>& list = pass == 1 ? heads : later;
			for (u32 k = 0; k < list.size(); ++k)
			{
				const u32 h = list[k];
				const KtOne& head = ones[h];
				const kt_prio::Collection c = head.v.c;
				const float left = kt_prio::allowance(c, pass);
				const float dear = kt_prio::cost(head.section);
				const bool first = pass == 1 && kt_prio::account().n[c] == 0 && left > 0.f;
				// kt (#1106): physic objects by their number too - their price is the physics step, not the spawn
				const float most = kt_prio::g_settings.physics_per_frame;
				const bool counted_out = c == kt_prio::physics && most > 0.f && float(kt_prio::account().n[c]) >= most;
				const bool go = head.v.mandatory || (!counted_out && (first || (left > 0.f && dear <= left)));
				if (!go)
				{
					if (pass == 1)
						later.push_back(h);
					else
					{
						waiting.push_back(h);
						waiting_ids.insert(head.obj);
						auto mine = own.find(h);
						if (mine != own.end())
							for (u32 j : mine->second)
							{
								waiting.push_back(j);
								waiting_ids.insert(ones[j].obj);
							}
						kt_prio::deferred(c);
					}
					continue;
				}
				if (head.v.mandatory)
					kt_prio::mandatory_one();
				CTimer one_timer;
				one_timer.Start();
				kt_spawn_one(events_to_process[h]);
				const float head_ms = one_timer.GetElapsed_sec() * 1000.f;
				auto mine = own.find(h);
				if (mine != own.end())
					for (u32 j : mine->second)
						kt_spawn_one(events_to_process[j]);
				const float ms = one_timer.GetElapsed_sec() * 1000.f;
				kt_prio::spend(c, ms);
				if (CObject* spawned = head.parent == 0xffff ? Objects.net_Find(head.obj) : nullptr)
				{
					if (!spawned->getDestroy())
					{
						kt_prio::cost_seen(head.section, ms); // with its things: what taking it costs a frame
						kt_prio::remember(head.obj, head.v);
						if (ai().get_alife())
							kt_prio::appeared(head.obj, ai().alife().objects().object(head.obj, true), head_ms);
					}
				}
				else if (head.parent != 0xffff)
					kt_prio::remember(head.obj, head.v);
				if (mine != own.end())
					for (u32 j : mine->second)
						kt_prio::remember(ones[j].obj, head.v);
			}
		}
		// what is no spawn: in its order, after the spawns; one for an object that waits waits with it
		for (u32 i = 0; i < n; ++i)
		{
			if (ones[i].head != u32(-1))
				continue;
			if (waiting_ids.count(events_to_process[i].destination))
			{
				waiting.push_back(i);
				continue;
			}
			kt_spawn_one(events_to_process[i]);
		}
		if (!waiting.empty())
		{
			g_kt_chunk.busy();
			std::sort(waiting.begin(), waiting.end()); // the order they came in; the sort puts them right next frame
			xrSRWLockGuard g(prefetch_lock);
			auto& queue = spawn_events->queue;
			xr_vector<NET_Event> back;
			back.reserve(waiting.size());
			for (u32 i : waiting)
				back.push_back(events_to_process[i]);
			queue.insert(queue.begin(), back.begin(), back.end());
			// the prefetch data of those that wait goes back with them (kt_spawn_one erases what it took)
			for (auto& kept : spawn_events_data_copy)
				if (waiting_ids.count(kept.first))
					spawn_events_data->emplace(kept.first, kept.second);
			static u32 kt_deferred = 0;
			const u32 nd = ++kt_deferred;
			if ((nd & (nd - 1)) == 0)
				Msg("* [kt prio] spawns: %u of %u wait for the next frame after %.1f ms (%u times so far)", u32(waiting.size()), n,
				    frame_timer.GetElapsed_sec() * 1000.f, nd);
		}
	}
}
#endif

void CLevel::ProcessGameEvents()
{
	PROF_EVENT("ProcessGameEvents", PROF_CAT(GameLogic));

	xr_vector<NET_Event> events_to_process;
	xr_vector<prefetch_event> events_to_prefetch;
	{
		xrSRWLockGuard g(prefetch_lock);
		if (!game_events->queue.empty())
		{
			events_to_process.swap(game_events->queue);
		}
	}

	// Game events
	{
		for (auto it = events_to_process.begin(); it != events_to_process.end(); )
		{
			PROF_EVENT("ProcessGameEvents game_events queue", PROF_CAT(GameLogic));
			u16 ID = it->ID;
			u16 dest = it->destination;
			u16 type = it->type;

			auto data = make_intrusive<ProcessGameEventsData>();
			auto& P = data->P;
			it->implication(P);

//AVO: spawn antifreeze implementation, originally by alpet, reritten by demonized
#ifdef SPAWN_ANTIFREEZE
			if (spawn_antifreeze && g_bootComplete)
			{
				// Postpone M_EVENT for postponed spawns
				//if (M_EVENT == ID && PostponedSpawn(dest))
				//{
				//	game_events->insert(P);
				//	Msg("[ProcessGameEvents] postponed M_EVENT, object in prefetch queue: obj_id %d", dest);
				//	it = game_events->queue.erase(it); // remove current event
				//	continue;
				//}

				// add to prefetch_events queue for postponed spawn
				if (M_SPAWN == ID)
				{
					PROF_EVENT("ProcessGameEvents M_SPAWN", PROF_CAT(GameLogic));

					u16 parent_id;
					shared_str section;
					u16 obj_id = GetSpawnInfo(P, parent_id, section);

					static auto isValidToPrefetch = [](u16 parent_id, shared_str& section, u16 obj_id, NET_Packet& P) {
						if (pSettings->line_exist("spawn_antifreeze_ignore", section))
						{
							return false;
						}

						bool valid = true;

						if (pSettings->line_exist(section.c_str(), "class"))
						{
							auto c = pSettings->r_string(section.c_str(), "class");

							// Do not prefetch fake missiles of a weapon
							valid &= strstr(c, "G_RPG7") == nullptr;
							valid &= strstr(c, "G_FAKE") == nullptr;

							// Do not prefetch helicopters
							valid &= strstr(c, "C_HLCP") == nullptr;
						}

						return valid;
					};

					if (isValidToPrefetch(parent_id, section, obj_id, P))
					{
						models_set models;

						static auto safe_insert = [](models_set& models, LPCSTR model) {
							if (model)
							{
								string_path modelWithoutExtension;
								xr_strcpy(modelWithoutExtension, model);
								xr_strlwr(modelWithoutExtension);
								if (strext(modelWithoutExtension)) *strext(modelWithoutExtension) = 0;

								if (xr_strcmp(modelWithoutExtension, "") != 0 && xr_strcmp(modelWithoutExtension, ".ogf") != 0)
									models.insert(modelWithoutExtension);
							}
						};

						// Insert visual from ltx
						if (pSettings->line_exist(section, "visual"))
						{
							safe_insert(models, pSettings->r_string(section, "visual"));
						}

						// Corpse visual
						/*if (pSettings->line_exist(section, "corpse_visual"))
						{
							safe_insert(models, pSettings->r_string(section, "corpse_visual"));
						}*/

						// Bloodsucker visual
						/*if (pSettings->line_exist(section, "Predator_Visual"))
						{
							safe_insert(models, pSettings->r_string(section, "Predator_Visual"));
						}*/

						auto obj = ai().alife().objects().object(obj_id);

						// Actual visual from alife object
						if (obj && obj->visual())
						{
							safe_insert(models, obj->visual()->get_visual());
						}

						if (!models.empty())
						{
							auto& E = data->E;
							E.p = P;
							E.models = models;
                            E.id = obj_id;
                            E.hasAlifeObject = obj != nullptr;

							events_to_prefetch.push_back(E);

							if (spawn_antifreeze_debug) Msg("[ProcessGameEvents] added M_SPAWN to prefetch_events: section %s, obj_id %d, parent_id %d, event_id %d", section.c_str(), obj_id, parent_id, dest);
							it++; // Move to next event
							continue;
						}
					}					

					// A child spawned before its postponed parent would drop to the ground where the parent stands
					if (parent_id != 0xffff && !Objects.net_Find(parent_id))
					{
						auto& E = data->E;
						E.p = P;
						E.id = obj_id;
						E.hasAlifeObject = ai().alife().objects().object(obj_id, true) != nullptr;

						events_to_prefetch.push_back(E);
						it++; // Move to next event
						continue;
					}
				}
			}
#endif
//-AVO
			it++; // Move to next event
			switch (ID)
			{
			case M_SPAWN:
				{
					PROF_EVENT("ProcessGameEvents M_SPAWN", PROF_CAT(GameLogic));

#ifdef SPAWN_ANTIFREEZE
					if (spawn_antifreeze_debug)
					{
						u16 parent_id;
						shared_str section;
						u16 obj_id = GetSpawnInfo(P, parent_id, section);
						Msg("[ProcessGameEvents] M_SPAWN: section %s, obj_id %d, parent_id %d, event_id %d", section.c_str(), obj_id, parent_id, dest);
					}
#endif

					u16 dummy16;
					P.r_begin(dummy16);
					cl_Process_Spawn(P);
					break;
				}
			case M_EVENT:
				{
					PROF_EVENT("ProcessGameEvents M_EVENT", PROF_CAT(GameLogic));
					cl_Process_Event(dest, type, P);
					break;
				}
			case M_MOVE_PLAYERS:
				{
					PROF_EVENT("ProcessGameEvents M_MOVE_PLAYERS", PROF_CAT(GameLogic));
					u8 Count = P.r_u8();
					for (u8 i = 0; i < Count; i++)
					{
						u16 ID = P.r_u16();
						Fvector NewPos, NewDir;
						P.r_vec3(NewPos);
						P.r_vec3(NewDir);
						CActor* OActor = smart_cast<CActor*>(Objects.net_Find(ID));
						if (0 == OActor)
							break;
						OActor->MoveActor(NewPos, NewDir);
					}
					auto& PRespond = data->PRespond;
					PRespond.w_begin(M_MOVE_PLAYERS_RESPOND);
					Send(PRespond, net_flags(TRUE, TRUE));
					break;
				}
			case M_STATISTIC_UPDATE:
				{
					PROF_EVENT("ProcessGameEvents M_STATISTIC_UPDATE", PROF_CAT(GameLogic));
					if (GameID() != eGameIDSingle)
						Game().m_WeaponUsageStatistic->OnUpdateRequest(&P);
					break;
				}
			case M_FILE_TRANSFER:
				{
					PROF_EVENT("ProcessGameEvents M_FILE_TRANSFER", PROF_CAT(GameLogic));
					if (m_file_transfer) // in case of net_Stop
						m_file_transfer->on_message(&P);
					break;
				}
			case M_GAMEMESSAGE:
				{
					PROF_EVENT("ProcessGameEvents M_GAMEMESSAGE", PROF_CAT(GameLogic));
					Game().OnGameMessage(P);
					break;
				}
			default:
				{
					VERIFY(0);
					break;
				}
			}
		}
	}

#ifdef SPAWN_ANTIFREEZE
	if (!events_to_prefetch.empty())
	{
		xrSRWLockGuard g(prefetch_lock);
		prefetch_events->insert(prefetch_events->end(), events_to_prefetch.begin(), events_to_prefetch.end());
		unpausePrefetchThreadSignal();
	}
#endif

	if (OnServer() && GameID() != eGameIDSingle)
		Game().m_WeaponUsageStatistic->Send_Check_Respond();
}

#ifdef DEBUG_MEMORY_MANAGER
extern Flags32 psAI_Flags;
extern float debug_on_frame_gather_stats_frequency;

struct debug_memory_guard
{
    inline debug_memory_guard()
    {
        mem_alloc_gather_stats(!!psAI_Flags.test(aiDebugOnFrameAllocs));
        mem_alloc_gather_stats_frequency(debug_on_frame_gather_stats_frequency);
    }
};
#endif

void CLevel::MakeReconnect()
{
	if (!Engine.Event.Peek("KERNEL:disconnect"))
	{
		Engine.Event.Defer("KERNEL:disconnect");
		char const* server_options = nullptr;
		char const* client_options = nullptr;
		if (m_caServerOptions.c_str())
		{
			server_options = xr_strdup(*m_caServerOptions);
		}
		else
		{
			server_options = xr_strdup("");
		}
		if (m_caClientOptions.c_str())
		{
			client_options = xr_strdup(*m_caClientOptions);
		}
		else
		{
			client_options = xr_strdup("");
		}
		Engine.Event.Defer("KERNEL:start", size_t(server_options), size_t(client_options));
	}
}

void CLevel::SkipMusicTrack()
{
	if (m_level_sound_manager)
		m_level_sound_manager->SkipMusicTrack();
}

// Seamless world experiment (kt): the actor over land whose level is not loaded yet - put there by the
// guide, the map, a script, or come faster than the neighbour - stands held where he is, with the
// screen darkened and the loader icon, until the land comes; he fell through the void before. Whose
// land a place is, the mask tells (0 the level, 1.. the attached ones; nobody's land is ours, always there).
// kt (#314): the loading screen stays until what is near the player is on the client. The 60 frames of the
// precache stop counting at 8 (5 starts the end of the screen); 30 s at most, whatever is left goes by the budget.
bool kt_load_pending(); // alife_dynamic_object.cpp
void CLevel::kt_hold_load_screen()
{
	static u32 kt_began = 0, kt_held = 0;
	if (!g_kt_chunk.active || g_kt_chunk.online_at_load <= 0.f || !ai().get_alife())
		return;
	if (!Device.dwPrecacheFrame)
	{
		if (kt_began)
			Msg("* [kt load] the screen took %u ms, %u frames of them waiting for what is within %.0f m", Device.dwTimeContinual - kt_began, kt_held, g_kt_chunk.online_at_load);
		kt_began = kt_held = 0;
		return;
	}
	if (!kt_began)
		kt_began = Device.dwTimeContinual;
	if (Device.dwPrecacheFrame > 8)
		return;
	bool empty;
	{
		xrSRWLockGuard g(prefetch_lock);
		empty = spawn_events->queue.empty() && prefetch_events->empty();
	}
	// #359/#360: a save loaded over the level already there (Game:QuickLoad - in the world every save is
	// of the one level) keeps the stream's set of the last game: the land under the player may still be on
	// its way, and the actor himself comes a few frames after the objects were removed. The screen stays
	// over both: the land was built 8 s after it, and the "loading screen key prompt" ran with db.actor nil.
	const bool land = g_kt_chunk.held || !g_actor;
	if (empty && !kt_load_pending() && !land)
		return;
	if (Device.dwTimeContinual - kt_began > (land ? 60000u : 30000u))
	{
		static u32 kt_late = 0;
		if (kt_late != kt_began)
			Msg("! [kt load] the screen does not wait any longer: 30 s, spawns %s", empty ? "done" : "still queued");
		kt_late = kt_began;
		return;
	}
	kt_held++;
	Device.dwPrecacheFrame = 8;
}

static void kt_hold_actor()
{
	static bool held = false;
	static Fvector at;
	static CTimer since;
	CActor* A = Actor();
	bool absent = false;
	if (g_kt_chunk.active && A && A->g_Alive() && !g_kt_chunk.mask.empty())
	{
		const Fvector& P = A->Position();
		if (held && P.distance_to(at) > 2.f) at = P; // put elsewhere again while held
		const u8 cell = g_kt_chunk.mask_at(P.x, P.z);
		const u32 owner = u32(cell & 0x7f);
		if (cell != 255 && owner < g_kt_chunk.mask_pieces)
			absent = owner == 0 ? !g_kt_chunk.base_loaded : (owner - 1 < g_kt_chunk.pieces.size() && !g_kt_chunk.pieces[owner - 1].loaded);
	}
	if (absent && !held)
	{
		held = true;
		at = A->Position();
		since.Start();
		Msg("* [kt hold] the actor is held at %.1f, %.1f, %.1f: the land of %s under him is not there yet", at.x, at.y, at.z,
		    u32(g_kt_chunk.mask_at(at.x, at.z) & 0x7f) == 0 ? "the level itself" : g_kt_chunk.pieces[u32(g_kt_chunk.mask_at(at.x, at.z) & 0x7f) - 1].name);
	}
	else if (!absent && held)
	{
		held = false;
		Msg("* [kt hold] the actor is let go after %.1f s: the land came", since.GetElapsed_sec());
	}
	g_kt_chunk.held = held;
	if (!held) return;
	g_kt_chunk.busy();
	Fmatrix M = A->XFORM();
	M.c = at;
	A->ForceTransform(M);
}

BOOL mt_ph_commander = FALSE;
BOOL mt_TaskManager = FALSE;
#if XRCORE_PROFILER == PROFILER_OPTICK
extern std::atomic<u32> g_prof_stalker_updates;
extern std::atomic<u32> g_prof_binder_updates;
#endif
void CLevel::OnFrame()
{
	PROF_EVENT("CLevel::OnFrame()", PROF_CAT(GameLogic));
    slPCLSetMarker(sl::PCLMarker::eSimulationStart, *Device.PCL_currentFrame);

	{
		KtZoneScope kt_zone(KtFrameCost::z_l_wallmarks); // kt (#942): the parts of logic
		// demonized: update wallmarks before rendering
		::Render->update_Wallmarks();
	}

    // kt (#539): the script animation ends the bones task deferred - here no pool task runs beside the main thread
    script_anim_flush(true);

#ifdef DEBUG_MEMORY_MANAGER
    debug_memory_guard __guard__;
#endif
#ifdef DEBUG
    DBG_RenderUpdate();
#endif
	Fvector temp_vector;
	{
		KtZoneScope kt_zone(KtFrameCost::z_l_world);
		m_feel_deny.feel_touch_update(temp_vector, 0.f);
	}
	if (GameID() != eGameIDSingle)
		psDeviceFlags.set(rsDisableObjectsAsCrows, true);
	else
		psDeviceFlags.set(rsDisableObjectsAsCrows, false);
	// commit events from bullet manager from prev-frame
	{
		KtZoneScope kt_zone(KtFrameCost::z_l_bullets);
		Device.Statistic->TEST0.Begin();
		BulletManager().CommitEvents();
		Device.Statistic->TEST0.End();
	}
	// Client receive
	if (net_isDisconnected())
	{
		if (OnClient() && GameID() != eGameIDSingle)
		{
#ifdef DEBUG
            Msg("--- I'm disconnected, so clear all objects...");
#endif
			ClearAllObjects();
		}
		Engine.Event.Defer("kernel:disconnect");
		return;
	}
	else
	{
		KtZoneScope kt_zone(KtFrameCost::z_l_net);
		Device.Statistic->netClient1.Begin();
		ClientReceive();
		Device.Statistic->netClient1.End();
	}
	
	{
		KtZoneScope kt_zone(KtFrameCost::z_l_events);
		ProcessGameEvents();
	}
#ifdef SPAWN_ANTIFREEZE
	{
		KtZoneScope kt_zone(KtFrameCost::z_l_spawn);
		bool queueEmpty = false;
		{
			xrSRWLockGuard g(prefetch_lock);
			queueEmpty = spawn_events->queue.empty();
		}
		if (!queueEmpty)
		{
			SortSpawnEventsQueue();
			ProcessSpawnEvents();
		}
		// kt (#772 step 4, #251): after the spawns, every frame - the textures of the models read ahead, from what the
		// frame left the living; the prefetch thread woken for the models asked (the main thread: its signal lives as
		// long as the level); the 60 s account
		if (kt_prio::active())
		{
			kt_prio::ahead_textures(kt_prio::allowance(kt_prio::living, 1)); // its own share: the textures never take the whole frame
			if (kt_prio::ahead_waiting())
				unpausePrefetchThreadSignal();
			kt_prio::report();
		}
	}
#endif

	{
		KtZoneScope kt_zone(KtFrameCost::z_l_world); // kt (#942): the parts of logic
		kt_hold_actor();
		kt_hold_load_screen();
	}

	if (m_bNeed_CrPr)
	{
		KtZoneScope kt_zone(KtFrameCost::z_l_net);
		make_NetCorrectionPrediction();
	}
	if (!g_dedicated_server)
	{
		KtZoneScope kt_zone(KtFrameCost::z_l_map); // the map and the tasks
		// the map update may run on the parallel thread so removals are reported to script from here
		MapManager().FlushRemovedNotify();

		if (g_mt_config.test(mtMap))
			Device.seqParallel.push_back(xr_make_delegate(m_map_manager, &CMapManager::Update));
		else
			MapManager().Update();

        if (!mt_TaskManager && Device.dwPrecacheFrame == 0)
            GameTaskManager().UpdateTasks();
	}

	// Inherited update
	inherited::OnFrame();
#if XRCORE_PROFILER == PROFILER_OPTICK
	PROF_TAG("stalker UpdateCL", g_prof_stalker_updates.exchange(0));
	PROF_TAG("binder updates", g_prof_binder_updates.exchange(0));
#endif
	// Draw client/server stats
	if (!g_dedicated_server && psDeviceFlags.test(rsStatistic))
	{
		CGameFont* F = UI().Font().pFontDI;
		if (!psNET_direct_connect)
		{
			if (IsServer())
			{
				const IServerStatistic* S = Server->GetStatistic();
				F->SetHeightI(0.015f);
				F->OutSetI(0.0f, 0.5f);
				F->SetColor(D3DCOLOR_XRGB(0, 255, 0));
				F->OutNext("IN:  %4d/%4d (%2.1f%%)", S->bytes_in_real, S->bytes_in,
				           100.f * float(S->bytes_in_real) / float(S->bytes_in));
				F->OutNext("OUT: %4d/%4d (%2.1f%%)", S->bytes_out_real, S->bytes_out,
				           100.f * float(S->bytes_out_real) / float(S->bytes_out));
				F->OutNext("client_2_sever ping: %d", net_Statistic.getPing());
				F->OutNext("SPS/Sended : %4d/%4d", S->dwBytesPerSec, S->dwBytesSended);
				F->OutNext("sv_urate/cl_urate : %4d/%4d", psNET_ServerUpdate, psNET_ClientUpdate);
				F->SetColor(D3DCOLOR_XRGB(255, 255, 255));
				struct net_stats_functor
				{
					xrServer* m_server;
					CGameFont* F;

					void operator()(IClient* C)
					{
						m_server->UpdateClientStatistic(C);
						F->OutNext("0x%08x: P(%d), BPS(%2.1fK), MRR(%2d), MSR(%2d), Retried(%2d), Blocked(%2d)",
						           //Server->game->get_option_s(*C->Name,"name",*C->Name),
						           C->ID.value(),
						           C->stats.getPing(),
						           float(C->stats.getBPS()), // /1024,
						           C->stats.getMPS_Receive(),
						           C->stats.getMPS_Send(),
						           C->stats.getRetriedCount(),
						           C->stats.dwTimesBlocked);
					}
				};
				net_stats_functor tmp_functor;
				tmp_functor.m_server = Server;
				tmp_functor.F = F;
				Server->ForEachClientDo(tmp_functor);
			}
			if (IsClient())
			{
				IPureClient::UpdateStatistic();
				F->SetHeightI(0.015f);
				F->OutSetI(0.0f, 0.5f);
				F->SetColor(D3DCOLOR_XRGB(0, 255, 0));
				F->OutNext("client_2_sever ping: %d", net_Statistic.getPing());
				F->OutNext("sv_urate/cl_urate : %4d/%4d", psNET_ServerUpdate, psNET_ClientUpdate);
				F->SetColor(D3DCOLOR_XRGB(255, 255, 255));
				F->OutNext("BReceivedPs(%2d), BSendedPs(%2d), Retried(%2d), Blocked(%2d)",
				           net_Statistic.getReceivedPerSec(),
				           net_Statistic.getSendedPerSec(),
				           net_Statistic.getRetriedCount(),
				           net_Statistic.dwTimesBlocked);
#ifdef DEBUG
                if (!pStatGraphR)
                {
                    pStatGraphR = xr_new<CStatGraph>();
                    pStatGraphR->SetRect(50, 700, 300, 68, 0xff000000, 0xff000000);
                    //m_stat_graph->SetGrid(0, 0.0f, 10, 1.0f, 0xff808080, 0xffffffff);
                    pStatGraphR->SetMinMax(0.0f, 65536.0f, 1000);
                    pStatGraphR->SetStyle(CStatGraph::stBarLine);
                    pStatGraphR->AppendSubGraph(CStatGraph::stBarLine);
                }
                pStatGraphR->AppendItem(float(net_Statistic.getBPS()), 0xff00ff00, 0);
                F->OutSet(20.f, 700.f);
                F->OutNext("64 KBS");
#endif
			}
		}
	}
	else
	{
#ifdef DEBUG
        if (pStatGraphR)
            xr_delete(pStatGraphR);
#endif
	}
#ifdef DEBUG
    g_pGamePersistent->Environment().m_paused = m_bEnvPaused;
#endif
	g_pGamePersistent->Environment().SetGameTime(GetEnvironmentGameDayTimeSec(),
	                                             game->GetEnvironmentGameTimeFactor());
	if (!mt_ph_commander)
	{
		PROF_EVENT("m_ph_commander", PROF_CAT(Script));
		KtZoneScope kt_zone(KtFrameCost::z_l_scripts);
		ai().script_engine().script_process(ScriptEngine::eScriptProcessorLevel)->update();

		{
			PROF_EVENT("ph_commander", PROF_CAT(Physics));
			m_ph_commander->update();
		}
		{
			PROF_EVENT("ph_commander_scripts", PROF_CAT(Script));
			m_ph_commander_scripts->update();
		}
	}

	{
		KtZoneScope kt_zone(KtFrameCost::z_l_world);
		kt_watch_location(); // seamless world experiment (kt)
	}
	// kt (#967, #521, Anomaly/GAMMA/Monolith): the scripts' heap for the frame journal's lua_kb/lua_mb and the
	// [kt perf] line - read once a frame on the main thread, only while the stages count (the plain game pays nothing)
	if (g_kt_frame.counting())
		g_kt_frame.lua_kb = u32(lua_gc(ai().script_engine().lua(), LUA_GCCOUNT, 0));

	// update static sounds
	if (!g_dedicated_server)
	{
		KtZoneScope kt_zone(KtFrameCost::z_l_sounds);
		if (g_mt_config.test(mtLevelSounds))
		{
			Device.seqParallel.push_back(xr_make_delegate(
				m_level_sound_manager, &CLevelSoundManager::Update));
		}
		else
			m_level_sound_manager->Update();
	}

	// defer LUA-GC-STEP
	if (!g_dedicated_server)
	{
		if (g_mt_config.test(mtLUA_GC))
			Device.seqParallel.push_back(xr_make_delegate(this, &CLevel::script_gc));
		else
		{
			KtZoneScope kt_zone(KtFrameCost::z_l_lua_gc);
			script_gc();
		}
	}
	if (pStatGraphR)
	{
		static float fRPC_Mult = 10.0f;
		static float fRPS_Mult = 1.0f;
		pStatGraphR->AppendItem(float(m_dwRPC) * fRPC_Mult, 0xffff0000, 1);
		pStatGraphR->AppendItem(float(m_dwRPS) * fRPS_Mult, 0xff00ff00, 0);
	}

	KtZoneScope kt_zone(KtFrameCost::z_l_attach);
	for (auto& pair : m_script_attachments)
    {
		pair.second->Update();
        pair.second->UpdateXFORM(nullptr, nullptr);
    }

	for (auto& light : g_pGamePersistent->ScriptLights)
		light->Update();

	for (auto& glow : g_pGamePersistent->ScriptGlows)
		glow->Update();

    slPCLSetMarker(sl::PCLMarker::eSimulationEnd, *Device.PCL_currentFrame);
}

int psLUA_GCSTEP = 300;
int psLua_ParallelGCStep = 75;
extern BOOL psLua_ParallelGC;
extern BOOL psLua_ParallelGC_debug;

// kt (#784, Anomaly/GAMMA/Monolith): the census of luabind's userdata by class (console lua_wrap_stats 1) - a
// [kt wrap] report a minute: how many wrappers of engine objects and owned values (vector(), copies, Lua classes)
// the scripts made, and how many pushes the instance cache answered. On the thread that runs Lua, like its counts.
static void kt_wrap_report()
{
	static u32 since_ms = 0;
	const u32 now = Device.dwTimeGlobal;
	if (!::luabind::detail::g_kt_push_stats)
	{
		if (since_ms)
		{
			::luabind::detail::kt_push_report(nullptr, 0., 0); // drop what was counted
			since_ms = 0;
		}
		return;
	}
	if (!since_ms)
	{
		::luabind::detail::kt_push_report(nullptr, 0., 0);
		since_ms = now ? now : 1;
		return;
	}
	if (now - since_ms < 60000)
		return;
	::luabind::detail::kt_push_report([](const char* line) { Msg("%s", line); }, (now - since_ms) / 1000., 25);
	since_ms = now;
}

// kt [perf] #1179 (Anomaly/GAMMA/Monolith): the call census of luabind (console lua_call_stats 1) - a [kt luabind]
// report a minute: how many calls a second the scripts make into C++ through exported methods and free functions,
// and the top 25 of them by name. The same clock as kt_wrap_report; the frame journal's lb_calls takes the total.
static void luabind_call_tick()
{
	static u32 since_ms = 0;
	const u32 now = Device.dwTimeGlobal;
	if (!::luabind::detail::g_kt_call_stats)
	{
		if (since_ms)
		{
			::luabind::detail::call_census_report(nullptr, 0., 0); // drop what was counted
			since_ms = 0;
		}
		return;
	}
	if (!since_ms)
	{
		::luabind::detail::call_census_report(nullptr, 0., 0);
		since_ms = now ? now : 1;
		return;
	}
	if (now - since_ms < 60000)
		return;
	::luabind::detail::call_census_report([](const char* line) { Msg("%s", line); }, (now - since_ms) / 1000., 25);
	since_ms = now;
}

void CLevel::script_gc()
{
	PROF_TAG("lua KB", lua_gc(ai().script_engine().lua(), LUA_GCCOUNT, 0));
	kt_wrap_report();
	luabind_call_tick();
	if (mt_ph_commander)
	{
		PROF_EVENT("m_ph_commander", PROF_CAT(Script));
		ai().script_engine().script_process(ScriptEngine::eScriptProcessorLevel)->update();

		{
			PROF_EVENT("ph_commander", PROF_CAT(Physics));
			m_ph_commander->update();
		}
		{
			PROF_EVENT("ph_commander_scripts", PROF_CAT(Script));
			m_ph_commander_scripts->update();
		}
	}
	if (!(psLua_ParallelGC && Device.LuaGC))
	{
		PROF_EVENT("CLevel::script_gc", PROF_CAT(Script));
		KtFrameScope kt_cost(KtFrameCost::lua_gc); // kt (#762): the journal's lua_gc
		KtGameScope kt_game_cost(KtFrameCost::gt_script_gc); // when it runs in seqParallel
		lua_gc_step_paced(ai().script_engine().lua(), psLUA_GCSTEP);
	}
	
}

// kt (Anomaly/GAMMA/Monolith, #762): lua_gc(LUA_GCSTEP) in the collector's pause starts a new cycle at once, whatever
// the threshold: the parallel steps (up to lua_parallel_gc_call_amount a frame) and script_gc ran the cycles back to
// back - one in 17-27 frames in the user's GAMMA (07.12, 60-75 MB heap), and the atomic phase of each, which LuaJIT
// cannot split, held the game thread ~30 ms while the main thread waited for it: half of all stutters, ~1.8 a second.
// Now the engine steps the collector only when a cycle is on or the heap has reached LuaJIT's own threshold (pause,
// 200 % of the heap left after the last cycle): the work of a cycle is the same, the cycles - and their atomic phases -
// as rare as the scripts' allocation makes them. lua_gc_pace 0 - the old way. Returns lua_gc's answer, or 2 when it
// did not step.
BOOL psLua_GCPace = FALSE; // 08.12 A/B (#764): pace 1 leaves fewer but 50-100 ms freezes - off until the user compares by hand
// kt (#762): LuaJIT's account of its last atomic phase (lj_gc.c atomic): a line in the log for each one over 10 ms -
// which part of it held the thread and how many userdata it walked
extern "C" double kt_lj_atomic_us[6];
extern "C" unsigned long long kt_lj_atomic_n[4];
extern "C" volatile long kt_lj_atomic_seq;
// kt (#762): where the scripts make their userdata - console lua_udata_sample <N>: every N-th one is put down to the
// first Lua line of its stack with its caller ("file:line < file:line"); every 60 s the top 20 go to the log as
// [kt udata] lines with the count of all userdata a second. The scripts' own vector(), luabind objects and the like:
// each is walked by every atomic phase of the GC until swept, and finalized one by one.
int psLua_UdataSample = 0;
extern "C" void (*kt_lj_udata_hook)(lua_State* L);
extern "C" unsigned int kt_lj_udata_every;
extern "C" unsigned long long kt_lj_udata_total;
static xr_map<xr_string, u32> kt_udata_sites;
static xrCriticalSection kt_udata_lock;
static void kt_udata_site(lua_State* L)
{
	string512 key;
	key[0] = 0;
	int found = 0;
	lua_Debug ar;
	for (int level = 0; level < 12 && found < 2 && lua_getstack(L, level, &ar); ++level)
	{
		if (!lua_getinfo(L, "Sl", &ar) || ar.currentline < 0)
			continue;
		string256 one;
		xr_sprintf(one, "%s%s:%d", found ? " < " : "", ar.short_src, ar.currentline);
		xr_strcat(key, one);
		++found;
	}
	if (!found)
		xr_strcpy(key, "(no Lua frame)");
	xrCriticalSection::raii guard(&kt_udata_lock);
	++kt_udata_sites[key];
}
static void kt_udata_report()
{
	kt_lj_udata_every = u32(psLua_UdataSample);
	kt_lj_udata_hook = psLua_UdataSample ? &kt_udata_site : nullptr;
	static u32 next_ms = 0;
	static unsigned long long total_before = 0;
	const u32 now = Device.dwTimeGlobal;
	if (!psLua_UdataSample)
	{
		next_ms = 0;
		return;
	}
	if (!next_ms)
	{
		next_ms = now + 60000;
		total_before = kt_lj_udata_total;
		xrCriticalSection::raii guard(&kt_udata_lock); // the sampling hook adds from the thread that runs Lua
		kt_udata_sites.clear();
		return;
	}
	if (now < next_ms)
		return;
	xr_vector<std::pair<u32, xr_string>> top;
	xrCriticalSection::raii guard(&kt_udata_lock);
	for (const auto& kv : kt_udata_sites)
		top.emplace_back(kv.second, kv.first);
	std::sort(top.begin(), top.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
	Msg("[kt udata] %.0f userdata a second over %.0f s, sampled 1 in %d, %u sites; top:",
	    double(kt_lj_udata_total - total_before) / ((now - next_ms + 60000) / 1000.), (now - next_ms + 60000) / 1000., psLua_UdataSample,
	    u32(kt_udata_sites.size()));
	for (size_t i = 0; i < top.size() && i < 20; ++i)
		Msg("[kt udata] %6u x%d  %s", top[i].first, psLua_UdataSample, top[i].second.c_str());
	kt_udata_sites.clear();
	total_before = kt_lj_udata_total;
	next_ms = now + 60000;
}
extern "C" volatile int kt_lj_atomic_on;
static void kt_lua_gc_atomic_log(lua_State* L)
{
	static long seen = 0;
	if (kt_lj_atomic_seq == seen)
		return;
	seen = kt_lj_atomic_seq;
	const double* us = kt_lj_atomic_us;
	const double total = us[0] + us[1] + us[2] + us[3] + us[4] + us[5];
	if (total < 10000.)
		return;
	Msg("[kt gc atomic] %.1f ms: left-overs %.1f, roots %.1f, grayagain %.1f (%llu KB), userdata %.1f (%llu walked, %llu KB to "
	    "finalize), their marks %.1f, weak %.1f (%llu tables); heap %d KB, pace %d, frame %u",
	    total / 1000., us[0] / 1000., us[1] / 1000., us[2] / 1000., kt_lj_atomic_n[2] >> 10, us[3] / 1000., kt_lj_atomic_n[0],
	    kt_lj_atomic_n[1] >> 10, us[4] / 1000., us[5] / 1000., kt_lj_atomic_n[3], lua_gc(L, LUA_GCCOUNT, 0), psLua_GCPace,
	    Device.dwFrame);
}
// kt (#936, engine-contract): without the keys and with lua_gc_pace 0 (the default) a step is upstream's lua_gc alone -
// no state reads, no clock, no log; LuaJIT's account of the atomic phase (kt_lj_atomic_on) and the [kt gc atomic]
// lines only while the stages count, lua_udata_sample by its own console value
int CLevel::lua_gc_step_paced(lua_State* L, int data)
{
	const bool kt_count = g_kt_frame.counting();
	kt_lj_atomic_on = kt_count ? 1 : 0;
	if (psLua_UdataSample || kt_lj_udata_hook)
		kt_udata_report();
	if (!psLua_GCPace && !kt_count)
		return lua_gc(L, LUA_GCSTEP, data);
	enum { pause = 0, atomic = 2 }; // LuaJIT's GCSpause, GCSatomic
	const int before = lua_gc(L, LUA_GCKTSTATE, 0);
	if (psLua_GCPace && before == (pause | 16))
	{
		if (kt_count) kt_lua_gc_atomic_log(L); // an atomic phase run by an allocation's own step (lj_gc_check)
		return 2;
	}
	if (!kt_count)
		return lua_gc(L, LUA_GCSTEP, data);
	const double from = kt_journal_now();
	const int res = lua_gc(L, LUA_GCSTEP, data);
	const float ms = float(kt_journal_now() - from);
	if (ms > g_kt_frame.gc_step_max_ms)
		g_kt_frame.gc_step_max_ms = ms;
	const int after = lua_gc(L, LUA_GCKTSTATE, 0) & 15;
	if ((before & 15) <= atomic && (after > atomic || res == 1)) // from the pause res 1 needs the atomic phase too
		g_kt_frame.mark(KtFrameCost::m_gc_atomic); // this step went through the atomic phase
	kt_lua_gc_atomic_log(L);
	return res;
}

// demonized: bind LuaGC call to be available in device.cpp
bool CLevel::Load(u32 dwNum)
{
    PROF_EVENT("CLevel::Load", PROF_CAT(Scene));
    inherited::Load(dwNum);
    Msg("Device.LuaGC bind");
    Device.LuaGC.bind(&CLevel::LuaGC);
    Device.LuaGCDebug.bind(&CLevel::LuaGCDebug);
    return true;
}

// demonized: called from Device, via Device.LuaGC pointer
int CLevel::LuaGC()
{
    return lua_gc_step_paced(ai().script_engine().lua(), psLua_ParallelGCStep); // kt (#762): 2 - not stepped
}
void CLevel::LuaGCDebug()
{
    static int mem_kb = 0;
    mem_kb = lua_gc(ai().script_engine().lua(), LUA_GCCOUNT, 0);
    Msg("[Lua] CLevel::LuaGCDebug mem_kb %llu, times performed %d", mem_kb, Device.LuaGCCount);
}

#ifdef DEBUG_PRECISE_PATH
void test_precise_path();
#endif

#ifdef DEBUG
extern Flags32 dbg_net_Draw_Flags;
#endif

extern void draw_wnds_rects();
extern bool use_reshade;
extern void render_reshade_effects();

extern int ps_r4_hdr10_pda; // NOTE: this is a hack to avoid double HDR tonemapping the PDA

void CLevel::OnRender()
{
	// PDA
	if (game && CurrentGameUI() && &CurrentGameUI()->GetPdaMenu() != nullptr)
	{
		CUIPdaWnd* pda = &CurrentGameUI()->GetPdaMenu();
		if (psActorFlags.test(AF_3D_PDA) && pda->IsShown())
		{
			RENDER_SCOPE(ui_pda_3d);
			ps_r4_hdr10_pda = 1; // !!! HACK !!!

			pda->Draw();
			CUICursor* cursor = &UI().GetUICursor();

			if (cursor)
			{
				static bool need_reset;
				bool is_top = CurrentGameUI()->TopInputReceiver() == pda;

				if (pda->IsEnabled() && is_top && !Console->bVisible)
				{
					if (need_reset)
					{
						need_reset = false;
						pda->ResetCursor();
					}

					Frect &pda_border = pda->m_cursor_box;
					Fvector2 cursor_pos = cursor->GetCursorPosition();

					if (!pda_border.in(cursor_pos))
					{
						clamp(cursor_pos.x, pda_border.left, pda_border.right);
						clamp(cursor_pos.y, pda_border.top, pda_border.bottom);
						cursor->SetUICursorPosition(cursor_pos);
					}

					Fvector2 cursor_pos_dif;
					cursor_pos_dif.set(cursor_pos);
					cursor_pos_dif.sub(pda->last_cursor_pos);
					pda->last_cursor_pos.set(cursor_pos);
					pda->MouseMovement(cursor_pos_dif.x, cursor_pos_dif.y);
				}
				else
					need_reset = true;

				if (is_top)
					cursor->OnRender();
			}
			Render->RenderToTarget(Render->rtPDA);

			ps_r4_hdr10_pda = 0;
		}

		if (Actor() && Actor()->m_bDelayDrawPickupItems)
		{
			Actor()->m_bDelayDrawPickupItems = false;
			Actor()->DrawPickupItems();
		}
	}

	inherited::OnRender();
	if (!game)
		return;
	Game().OnRender();
	{
		RENDER_SCOPE(ui_tracers);
		BulletManager().Render();
	}

	if (Device.m_SecondViewport.IsSVPFrame())
		Render->RenderToTarget(Render->rtSVP);

	if (use_reshade)
	{
		RENDER_SCOPE(reshade);
		render_reshade_effects();
	}

	{
		RENDER_SCOPE(ui_hud);
		HUD().RenderUI();
		extern void kt_render_loader_icon(); // seamless world experiment (kt), HUDManager.cpp
		kt_render_loader_icon();
	}

	{
		RENDER_SCOPE(script_debug);
		ScriptDebugRender();
	}

	for (u32 I = 0; I < Level().Objects.o_count(); I++)
	{
		CObject* _O = Level().Objects.o_get_by_iterator(I);
		CGameObject* obj = smart_cast<CGameObject*>(_O);
		if (obj) obj->DBGDrawPhysicsShell();
	}

	for (auto& pair : m_script_attachments)
		pair.second->DBGDrawPhysicsShell();

#ifdef DEBUG
    draw_wnds_rects();
    physics_world()->OnRender();
#endif
#ifdef DEBUG
    if (ai().get_level_graph())
        ai().level_graph().render();
#ifdef DEBUG_PRECISE_PATH
    test_precise_path();
#endif
    CAI_Stalker* stalker = smart_cast<CAI_Stalker*>(Level().CurrentEntity());
    if (stalker)
        stalker->OnRender();
    if (bDebug)
    {
        for (u32 I = 0; I < Level().Objects.o_count(); I++)
        {
            CObject* _O = Level().Objects.o_get_by_iterator(I);
            CAI_Stalker* stalker = smart_cast<CAI_Stalker*>(_O);
            if (stalker)
                stalker->OnRender();
            CCustomMonster* monster = smart_cast<CCustomMonster*>(_O);
            if (monster)
                monster->OnRender();
            CPhysicObject* physic_object = smart_cast<CPhysicObject*>(_O);
            if (physic_object)
                physic_object->OnRender();
            CSpaceRestrictor* space_restrictor = smart_cast<CSpaceRestrictor*>(_O);
            if (space_restrictor)
                space_restrictor->OnRender();
            CClimableObject* climable = smart_cast<CClimableObject*>(_O);
            if (climable)
                climable->OnRender();
            CTeamBaseZone* team_base_zone = smart_cast<CTeamBaseZone*>(_O);
            if (team_base_zone)
                team_base_zone->OnRender();
            if (GameID() != eGameIDSingle)
            {
                CInventoryItem* pIItem = smart_cast<CInventoryItem*>(_O);
                if (pIItem)
                    pIItem->OnRender();
            }
            if (dbg_net_Draw_Flags.test(dbg_draw_skeleton)) //draw skeleton
            {
                CGameObject* pGO = smart_cast<CGameObject*>	(_O);
                if (pGO && pGO != Level().CurrentViewEntity() && !pGO->H_Parent())
                {
                    if (pGO->Position().distance_to_sqr(Device.vCameraPosition) < 400.0f)
                    {
                        pGO->dbg_DrawSkeleton();
                    }
                }
            }
        }
        //  [7/5/2005]
        if (Server && Server->game) Server->game->OnRender();
        //  [7/5/2005]
        ObjectSpace.dbgRender();
        UI().Font().pFontStat->OutSet(170, 630);
        UI().Font().pFontStat->SetHeight(16.0f);
        UI().Font().pFontStat->SetColor(0xffff0000);
        if (Server)
            UI().Font().pFontStat->OutNext("Client Objects:      [%d]", Server->GetEntitiesNum());
        UI().Font().pFontStat->OutNext("Server Objects:      [%d]", Objects.o_count());
        UI().Font().pFontStat->OutNext("Interpolation Steps: [%d]", Level().GetInterpolationSteps());
        if (Server)
        {
            UI().Font().pFontStat->OutNext("Server updates size: [%d]", Server->GetLastUpdatesSize());
        }
        UI().Font().pFontStat->SetHeight(8.0f);
    }
#endif
	debug_renderer().render();
#ifdef DEBUG
    if (bDebug)
    {
        DBG().draw_object_info();
        DBG().draw_text();
        DBG().draw_level_info();
    }
    DBG().draw_debug_text();
    if (psAI_Flags.is(aiVision))
    {
        for (u32 I = 0; I < Level().Objects.o_count(); I++)
        {
            CObject* object = Objects.o_get_by_iterator(I);
            CAI_Stalker* stalker = smart_cast<CAI_Stalker*>(object);
            if (!stalker)
                continue;
            stalker->dbg_draw_vision();
        }
    }

    if (psAI_Flags.test(aiDrawVisibilityRays))
    {
        for (u32 I = 0; I < Level().Objects.o_count(); I++)
        {
            CObject* object = Objects.o_get_by_iterator(I);
            CAI_Stalker* stalker = smart_cast<CAI_Stalker*>(object);
            if (!stalker)
                continue;
            stalker->dbg_draw_visibility_rays();
        }
    }
#endif
}

void CLevel::ScriptDebugRender()
{
	if (!m_debug_render_queue.size() && !m_debug_render_queue_immediate.size())
		return;

	bool hasVisibleObj = false;
	auto it = m_debug_render_queue.begin();
	auto it_e = m_debug_render_queue.end();
	for (; it != it_e; ++it)
	{
		DBG_ScriptObject* obj = (*it).second;
		if (obj->m_visible) {
			hasVisibleObj = true;
			obj->Render();
		}
	}

	if (m_debug_render_queue_immediate.size())
    {
        hasVisibleObj = true;

        for (auto& obj : m_debug_render_queue_immediate)
        {
            obj->Render();
            xr_delete(obj);
        }

        m_debug_render_queue_immediate.clear_and_free();
	}

	// demonized: fix of showing console window when there are no visible gizmos 
	if (hasVisibleObj)
		DRender->OnFrameEnd();
}

script_attachment* CLevel::add_attachment(LPCSTR name, script_attachment* att)
{
	R_ASSERT(att);
	remove_child(name, true);
	m_script_attachments.emplace(mk_pair(name, att));
	return att;
}

script_attachment* CLevel::get_attachment(LPCSTR name)
{
	if (m_script_attachments.size())
	{
		auto& att = m_script_attachments.find(name);
		if (att != m_script_attachments.end())
			return att->second;
	}

	return nullptr;
}

void CLevel::remove_child(LPCSTR name, bool destroy)
{
	script_attachment* attachment = get_attachment(name);
	if (!attachment)
		return;

	if (destroy)
		xr_delete(attachment);

	m_script_attachments.erase(name);
}

void CLevel::remove_attachment(script_attachment* child)
{
	if (!child) return;
	if (m_script_attachments.size())
	{
		script_attachment* attachment = get_attachment(child->GetName());
		if (!attachment || attachment != child)
			return;

		remove_child(child->GetName(), true);
	}
}

void CLevel::iterate_attachments(::luabind::functor<bool> functor)
{
	if (!m_script_attachments.size())
		return;

	for (auto& pair : m_script_attachments)
		if (functor(pair.first.c_str(), pair.second) == true)
			return;
}

void CLevel::OnEvent(EVENT E, u64 P1, u64 /**P2/**/)
{
	if (E == eEntitySpawn)
	{
		char Name[128];
		Name[0] = 0;
		sscanf(LPCSTR(P1), "%s", Name);
		Level().g_cl_Spawn(Name, 0xff, M_SPAWN_OBJECT_LOCAL, Fvector().set(0, 0, 0));
	}
	else if (E == eChangeRP && P1)
	{
	}
	else if (E == eDemoPlay && P1)
	{
		char* name = (char*)P1;
		string_path RealName;
		xr_strcpy(RealName, name);
		xr_strcat(RealName, ".xrdemo");
		Cameras().AddCamEffector(xr_new<CDemoPlay>(RealName, 1.3f, 0));
	}
	else if (E == eChangeTrack && P1)
	{
		// int id = atoi((char*)P1);
		// Environment->Music_Play(id);
	}
	else if (E == eEnvironment)
	{
		// int id=0; float s=1;
		// sscanf((char*)P1,"%d,%f",&id,&s);
		// Environment->set_EnvMode(id,s);
	}
}

void CLevel::AddObject_To_Objects4CrPr(CGameObject* pObj)
{
	if (!pObj)
		return;
	for (CGameObject* obj : pObjects4CrPr)
	{
		if (obj == pObj)
			return;
	}
	pObjects4CrPr.push_back(pObj);
}

void CLevel::AddActor_To_Actors4CrPr(CGameObject* pActor)
{
	if (!pActor)
		return;
	if (!smart_cast<CActor*>(pActor)) return;
	for (CGameObject* act : pActors4CrPr)
	{
		if (act == pActor)
			return;
	}
	pActors4CrPr.push_back(pActor);
}

void CLevel::RemoveObject_From_4CrPr(CGameObject* pObj)
{
	if (!pObj)
		return;
	auto objIt = std::find(pObjects4CrPr.begin(), pObjects4CrPr.end(), pObj);
	if (objIt != pObjects4CrPr.end())
	{
		pObjects4CrPr.erase(objIt);
	}
	auto aIt = std::find(pActors4CrPr.begin(), pActors4CrPr.end(), pObj);
	if (aIt != pActors4CrPr.end())
	{
		pActors4CrPr.erase(aIt);
	}
}

void CLevel::make_NetCorrectionPrediction()
{
	m_bNeed_CrPr = false;
	m_bIn_CrPr = true;
	u64 NumPhSteps = physics_world()->StepsNum();
	physics_world()->StepsNum() -= m_dwNumSteps;
	if (ph_console::g_bDebugDumpPhysicsStep && m_dwNumSteps > 10)
	{
		Msg("!!!TOO MANY PHYSICS STEPS FOR CORRECTION PREDICTION = %d !!!", m_dwNumSteps);
		m_dwNumSteps = 10;
	}
	physics_world()->Freeze();
	//setting UpdateData and determining number of PH steps from last received update
	for (CGameObject* obj : pObjects4CrPr)
	{
		if (!obj)
			continue;
		obj->PH_B_CrPr();
	}
	//first prediction from "delivered" to "real current" position
	//making enought PH steps to calculate current objects position based on their updated state
	for (u32 i = 0; i < m_dwNumSteps; i++)
	{
		physics_world()->Step();

		for (CGameObject* act : pActors4CrPr)
		{
			if (!act || act->CrPr_IsActivated())
				continue;
			act->PH_B_CrPr();
		}
	}
	for (CGameObject* obj : pObjects4CrPr)
	{
		if (!obj)
			continue;
		obj->PH_I_CrPr();
	}
	if (!InterpolationDisabled())
	{
		for (u32 i = 0; i < lvInterpSteps; i++) //second prediction "real current" to "future" position
		{
			physics_world()->Step();
		}
		for (CGameObject* obj : pObjects4CrPr)
		{
			if (!obj)
				continue;
			obj->PH_A_CrPr();
		}
	}
	physics_world()->UnFreeze();
	physics_world()->StepsNum() = NumPhSteps;
	m_dwNumSteps = 0;
	m_bIn_CrPr = false;
	pObjects4CrPr.clear();
	pActors4CrPr.clear();
}

u32 CLevel::GetInterpolationSteps()
{
	return lvInterpSteps;
}

void CLevel::UpdateDeltaUpd(u32 LastTime)
{
	u32 CurrentDelta = LastTime - m_dwLastNetUpdateTime;
	if (CurrentDelta < m_dwDeltaUpdate)
		CurrentDelta = iFloor(float(m_dwDeltaUpdate * 10 + CurrentDelta) / 11);
	m_dwLastNetUpdateTime = LastTime;
	m_dwDeltaUpdate = CurrentDelta;
	if (0 == g_cl_lvInterp)
		ReculcInterpolationSteps();
	else if (g_cl_lvInterp > 0)
	{
		lvInterpSteps = iCeil(g_cl_lvInterp / fixed_step);
	}
}

void CLevel::ReculcInterpolationSteps()
{
	lvInterpSteps = iFloor(float(m_dwDeltaUpdate) / (fixed_step * 1000));
	if (lvInterpSteps > 60)
		lvInterpSteps = 60;
	if (lvInterpSteps < 3)
		lvInterpSteps = 3;
}

bool CLevel::InterpolationDisabled()
{
	return g_cl_lvInterp < 0;
}

void CLevel::SetNumCrSteps(u32 NumSteps)
{
	m_bNeed_CrPr = true;
	if (m_dwNumSteps > NumSteps)
		return;
	m_dwNumSteps = NumSteps;
	if (m_dwNumSteps > 1000000)
	{
		VERIFY(0);
	}
}

ALife::_TIME_ID CLevel::GetStartGameTime()
{
	return (game->GetStartGameTime());
}

ALife::_TIME_ID CLevel::GetGameTime()
{
	return (game->GetGameTime());
}

ALife::_TIME_ID CLevel::GetEnvironmentGameTime()
{
	return (game->GetEnvironmentGameTime());
}

u8 CLevel::GetDayTime()
{
	u32 dummy32, hours;
	GetGameDateTime(dummy32, dummy32, dummy32, hours, dummy32, dummy32, dummy32);
	VERIFY(hours < 256);
	return u8(hours);
}

float CLevel::GetGameDayTimeSec()
{
	return (float(s64(GetGameTime() % (24 * 60 * 60 * 1000))) / 1000.f);
}

u32 CLevel::GetGameDayTimeMS()
{
	return (u32(s64(GetGameTime() % (24 * 60 * 60 * 1000))));
}

float CLevel::GetEnvironmentGameDayTimeSec()
{
	return (float(s64(GetEnvironmentGameTime() % (24 * 60 * 60 * 1000))) / 1000.f);
}

void CLevel::GetGameDateTime(u32& year, u32& month, u32& day, u32& hours, u32& mins, u32& secs, u32& milisecs)
{
	split_time(GetGameTime(), year, month, day, hours, mins, secs, milisecs);
}

float CLevel::GetGameTimeFactor()
{
	return (game ? game->GetGameTimeFactor() : 1.0f);
}

void CLevel::SetGameTimeFactor(const float fTimeFactor)
{
	game->SetGameTimeFactor(fTimeFactor);
}

void CLevel::SetGameTimeFactor(ALife::_TIME_ID GameTime, const float fTimeFactor)
{
	game->SetGameTimeFactor(GameTime, fTimeFactor);
}

void CLevel::SetEnvironmentGameTimeFactor(u64 const& GameTime, float const& fTimeFactor)
{
	if (!game)
		return;
	game->SetEnvironmentGameTimeFactor(GameTime, fTimeFactor);
}

bool CLevel::IsServer()
{
	if (!Server || IsDemoPlayStarted())
		return false;
	return true;
}

bool CLevel::IsClient()
{
	if (IsDemoPlayStarted())
		return true;
	if (Server)
		return false;
	return true;
}

void CLevel::OnAlifeSimulatorUnLoaded()
{
	MapManager().ResetStorage();
	GameTaskManager().ResetStorage();
	delete_data(m_debug_render_queue);
	delete_data(m_debug_render_queue_immediate);
}

void CLevel::OnAlifeSimulatorLoaded()
{
	MapManager().ResetStorage();
	GameTaskManager().ResetStorage();
	delete_data(m_debug_render_queue);
	delete_data(m_debug_render_queue_immediate);
}

void CLevel::OnSessionTerminate(LPCSTR reason)
{
	MainMenu()->OnSessionTerminate(reason);
}

u32 GameID()
{
	return Game().Type();
}

CZoneList* CLevel::create_hud_zones_list()
{
	hud_zones_list = xr_new<CZoneList>();
	hud_zones_list->clear();
	return hud_zones_list;
}

bool CZoneList::feel_touch_contact(CObject* O)
{
	TypesMapIt it = m_TypesMap.find(O->cNameSect());
	bool res = (it != m_TypesMap.end());
	CCustomZone* pZone = smart_cast<CCustomZone*>(O);
	if (pZone && !pZone->IsEnabled())
	{
		res = false;
	}
	return res;
}

CZoneList::CZoneList()
{
}

CZoneList::~CZoneList()
{
	clear();
	destroy();
}

// Seamless world experiment (kt): how far the player is, on foot, from the level and from every
// attached piece - for the rule that holds levels loaded (-kt_reach). Not known when the camera
// is away from the actor (the free camera) or the actor is off the AI map.
bool CLevel::kt_reach(xr_vector<float>& metres)
{
	if (!ai().get_level_graph() || !ai().level_graph().kt_own_vertex_count()) return false;
	CActor* actor = Actor();
	if (!actor) return false;
	const CLevelGraph& graph = ai().level_graph();
	const u32 node = actor->ai_location().level_vertex_id();
	if (!graph.valid_vertex_id(node)) return false;
	if (Device.vCameraPosition.distance_to_xz(actor->Position()) > 30.f) return false;
	if (graph.vertex_position(node).distance_to_xz(actor->Position()) > 15.f) return false;
	metres.resize(1 + g_kt_chunk.pieces.size());
	for (u32 i = 0; i < metres.size(); i++) metres[i] = graph.kt_reach(i, node);
	return true;
}

// Seamless world experiment (kt): where in the world the actor is. The levels put together are one
// level for the engine; this is the one of them the actor's vertex of the world graph came from.
u32 CLevel::kt_location_id() const
{
	if (!ai().get_game_graph()) return u32(-1);
	const CGameGraph& graph = ai().game_graph();
	const u32 played = ai().get_level_graph() ? u32(ai().level_graph().level_id()) : u32(-1);
	CActor* actor = g_actor; // not Actor(): this is asked while the level is still being loaded, before the game is there
	if (!actor || !graph.kt_placed()) return played;
	const u32 vertex = actor->ai_location().game_vertex_id();
	if (!graph.valid_vertex_id(vertex)) return played;
	const u32 level = graph.kt_level(vertex);
	return graph.kt_in_world(level) ? level : played;
}

shared_str CLevel::kt_location_name() const
{
	const u32 location = kt_location_id();
	if (location != u32(-1))
	{
		const GameGraph::LEVEL_MAP& levels = ai().game_graph().header().levels();
		GameGraph::LEVEL_MAP::const_iterator I = levels.find(GameGraph::_LEVEL_ID(location));
		if (I != levels.end()) return (*I).second.name();
	}
	return name();
}

// The location of a node is the level of its vertex of the world graph by the cross table - as the
// actor's own (CGameObject takes his vertex so). A node of our land between levels has the vertex of
// the nearest level's node; the line where that flips lies anywhere in our land, often hundreds of
// metres from either level's own nodes, so the way is counted to nodes of the location, not of the
// level's piece of the map. The search stops at -kt_location_depth: further is all the same.
float CLevel::kt_location_way(u32 location) const
{
	if (!ai().get_level_graph() || !ai().get_cross_table() || !ai().get_game_graph() || !g_actor) return -1.f;
	const CLevelGraph& graph = ai().level_graph();
	const u32 start = g_actor->ai_location().level_vertex_id();
	if (!graph.valid_vertex_id(start) || graph.vertex_position(start).distance_to_xz(g_actor->Position()) > 15.f)
		return -1.f;
	const CGameLevelCrossTable& cross = ai().cross_table();
	const CGameGraph& world = ai().game_graph();
	const u32 count = graph.header().vertex_count();
	auto location_of = [&](u32 node)
	{
		const u32 vertex = cross.vertex(node).game_vertex_id();
		return world.valid_vertex_id(vertex) ? u32(world.kt_level(vertex)) : u32(-1);
	};
	const float limit = g_kt_chunk.location_depth;
	const float cell = graph.header().cell_size(), diagonal = cell * 1.41421356f;
	// a link is to the next cell; the game's own maps have a stray one that leads far away
	auto next_to = [&](u32 a, u32 b)
	{
		const Fvector A = graph.vertex_position(a), B = graph.vertex_position(b);
		return _abs(A.x - B.x) + _abs(A.z - B.z) < cell * 2.5f;
	};
	typedef std::pair<float, u32> Item;
	std::priority_queue<Item, xr_vector<Item>, std::greater<Item> > queue;
	std::unordered_map<u32, float> metres;
	metres.reserve(4096);
	metres[start] = 0.f;
	queue.push(Item(0.f, start));
	while (!queue.empty())
	{
		const Item top = queue.top();
		queue.pop();
		if (top.first > metres[top.second]) continue;
		if (location_of(top.second) == location) return top.first;
		const CLevelGraph::CVertex* V = graph.vertex(top.second);
		u32 side[4];
		for (int k = 0; k < 4; k++)
		{
			side[k] = V->link(k);
			if (side[k] >= count || !next_to(top.second, side[k])) side[k] = u32(-1);
		}
		auto reach = [&](u32 node, float way)
		{
			if (way > limit) return;
			std::unordered_map<u32, float>::iterator I = metres.find(node);
			if (I != metres.end() && I->second <= way) return;
			metres[node] = way;
			queue.push(Item(way, node));
		};
		for (int k = 0; k < 4; k++)
		{
			if (side[k] == u32(-1)) continue;
			reach(side[k], top.first + cell);
			// corners cut where both sides are open, as kt_build_reach counts
			if (side[(k + 1) & 3] == u32(-1)) continue;
			const u32 corner = graph.vertex(side[k])->link((k + 1) & 3);
			if (corner < count && next_to(side[k], corner)) reach(corner, top.first + diagonal);
		}
	}
	return flt_max;
}

// Seamless world experiment (kt): what a level change told the scripts in the game - "the actor is
// on another level now" - is told here when he walks over a seam. His location by the world graph
// changes the moment his vertex does, somewhere in the land between the levels, and goes back with
// one step; the event waits until he is deep in the new location: further than -kt_location_depth
// metres of walking from the nearest node of the one he left (kt_location_way), or there for its
// seconds. A step back first cancels it.
// Scripts get "actor_on_location_change" (old name, new name) through SendScriptCallback, as the
// seams' script sent it by itself before; the one who listens adds the callback (AddScriptCallback).
void CLevel::kt_watch_location()
{
	KtLocationWatch& W = m_kt_location_watch;
	if (!g_kt_chunk.active || !g_actor || !ai().get_game_graph() || !ai().game_graph().kt_placed()) return;
	const u32 now = Device.dwTimeGlobal;
	if (now < W.checked) return;
	W.checked = now + 200;

	const u32 location = kt_location_id();
	if (location == u32(-1)) return;
	if (W.told == u32(-1))
	{
		// the location the game was loaded on is not news
		W.told = location;
		return;
	}
	if (location == W.told)
	{
		W.next = u32(-1);
		return;
	}
	if (location != W.next)
	{
		W.next = location;
		W.since = now;
	}
	const float way = kt_location_way(W.told);
	const float seconds = float(now - W.since) / 1000.f;
	if (!(way >= 0.f && way > g_kt_chunk.location_depth) && seconds <= g_kt_chunk.location_wait) return;

	const GameGraph::LEVEL_MAP& levels = ai().game_graph().header().levels();
	GameGraph::LEVEL_MAP::const_iterator from = levels.find(GameGraph::_LEVEL_ID(W.told));
	GameGraph::LEVEL_MAP::const_iterator to = levels.find(GameGraph::_LEVEL_ID(location));
	W.told = location;
	W.next = u32(-1);
	if (from == levels.end() || to == levels.end()) return;
	string64 metres;
	if (way < 0.f) xr_strcpy(metres, "?");
	else if (way == flt_max) xr_sprintf(metres, "over %.0f", g_kt_chunk.location_depth);
	else xr_sprintf(metres, "%.0f", way);
	Msg("* [kt location] %s -> %s: %s m of walking from %s, %.1f s there", *(*from).second.name(), *(*to).second.name(),
	    metres, *(*from).second.name(), seconds);
	luabind::functor<void> send;
	if (ai().script_engine().functor("_G.SendScriptCallback", send))
		send("actor_on_location_change", *(*from).second.name(), *(*to).second.name());
}

// Maps are drawn in a level's own coordinates, the world lives in the base level's.
Fvector CLevel::kt_level_offset(LPCSTR level_name) const
{
	Fvector offset;
	offset.set(0, 0, 0);
	if (!g_kt_chunk.active || !level_name) return offset;
	for (u32 i = 0; i < g_kt_chunk.pieces.size(); i++)
		if (0 == stricmp(g_kt_chunk.pieces[i].name, level_name)) return g_kt_chunk.pieces[i].offset;
	return offset;
}

bool CLevel::kt_level_in_world(LPCSTR level_name) const
{
	if (!g_kt_chunk.active || !level_name) return false;
	if (0 == stricmp(*name(), level_name)) return true;
	for (u32 i = 0; i < g_kt_chunk.pieces.size(); i++)
		if (0 == stricmp(g_kt_chunk.pieces[i].name, level_name)) return true;
	return false;
}
