#ifndef __XR_OBJECT_LIST_H__
#define __XR_OBJECT_LIST_H__

// refs
class ENGINE_API CObject;
class NET_Packet;

// kt (Anomaly, GAMMA, Monolith; #771): how the destroy queue lets objects go. Every live object is told of every
// departing one (net_Relcase); a mass offline of 2-3 thousand objects on a level of 11 thousand cost 1.2-2.2 s in one
// frame, the live objects walked once per departing object. Now they are walked once per batch of departing objects:
// -kt_relcase_batch <n> (64; 1 - one at a time, as it was). -kt_destroy_per_frame <n>: at most so many objects of
// the destroy queue go in a frame, the rest wait for the next ones (0 - all, as it was); a frame budget may set it.
// Read once from the command line by the first CObjectList.
extern ENGINE_API u32 g_kt_relcase_batch;
extern ENGINE_API u32 g_kt_destroy_per_frame;
// kt (#772): the destroy queue goes in a frame until so many ms are spent, a batch at least (0 - no time limit)
extern ENGINE_API float g_kt_destroy_budget_ms;

// kt (#771): where a departing object's time goes. -kt_destroy_parts (console kt_destroy_parts 1): the destroy queue
// times its parts and CGameObject::net_Destroy its own, by section too; once the queue is empty after at least 64
// objects one '[kt destroy parts]' line and the dearest sections go to the log. Off - one bool read per object.
struct KtDestroyParts
{
	int on;
	u32 n;
	// the destroy queue (ms)
	float relcase, sound, callbacks, hud, net_destroy, free;
	// inside CGameObject::net_Destroy (ms): the script functor _G.CGameObject_NetDestroy, the inherited chain
	// (physics, inventory, CObject), unregister and level lists, the script binder's net_destroy, the lua object
	float g_functor, g_inherited, g_level, g_binder, g_lua;
	u32 relcase_callbacks, live; // at the last batch: relcase callbacks registered, live objects
};
extern ENGINE_API KtDestroyParts g_kt_destroy_parts;

class ENGINE_API CObjectList
{
private:
	// data
	//. xr_map<u32,CObject*> map_NETID;
	CObject* map_NETID[0xffff];

private:
	typedef xr_vector<CObject*> Objects;

private:
    Objects force_destroy_queue;
	Objects destroy_queue;
	Objects objects_active;
	Objects objects_sleeping;
	Objects m_crows[2];
	u32 m_owner_thread_id;

public:
	typedef xr_delegate<void(CObject*)> RELCASE_CALLBACK;

	struct SRelcasePair
	{
		int* m_ID;
		RELCASE_CALLBACK m_Callback;

		SRelcasePair(int* id, RELCASE_CALLBACK cb) : m_ID(id), m_Callback(cb)
		{
		}

		bool operator==(RELCASE_CALLBACK cb) { return m_Callback == cb; }
	};

	typedef xr_vector<SRelcasePair> RELCASE_CALLBACK_VEC;
	RELCASE_CALLBACK_VEC m_relcase_callbacks;

	void relcase_register(RELCASE_CALLBACK, int*);
	void relcase_unregister(int*);

    RELCASE_CALLBACK_VEC m_relcase_visual_callbacks;
    void relcase_visual_register(RELCASE_CALLBACK, int*);
    void relcase_visual_unregister(int*);
    void relcase_visual_invoke(CObject* obj);

public:
	// methods
	CObjectList();
	~CObjectList();

	CObject* FindObjectByName(shared_str name);
	CObject* FindObjectByName(LPCSTR name);
	CObject* FindObjectByCLS_ID(CLASS_ID cls);

	void Load();
	void Unload();

	CObject* Create(LPCSTR name);
	void Destroy(CObject* O);

	void SingleUpdate(CObject* O);
	void Update(bool bForce);
    void ProcessDestroyQueue();
    // kt (#786): the whole queue, without the frame's cap - for a level that goes as a whole (remove_objects,
    // net_Stop): objects must not outlive the actor there
    void ProcessDestroyQueueWhole();
    // kt (#771): cap - at most so many objects of the queue, its last ones (0 - all)
    // kt (#772): budget_ms - stop between batches once so many ms are spent (0 - no limit)
    void ProcessDestroyQueueImpl(Objects& queue, u32 cap = 0, float budget_ms = 0.f);
	// kt (#771): an object still waiting in the destroy queue goes now (a new object of its id is being spawned)
	bool kt_destroy_now(CObject* O);
	// kt (#772 step 3): the least important at the queue's end (they go first)
	void kt_order_destroy_queue();
    void ClearProcessDestroyQueueFromDevice();

	void net_Register(CObject* O);
	void net_Unregister(CObject* O);

	u32 net_Export(NET_Packet* P, u32 _start, u32 _count); // return next start
	void net_Import(NET_Packet* P);

	ICF CObject* net_Find(u16 ID) const
	{
		if (ID == u16(-1))
			return (0);

		return (map_NETID[ID]);
	}

	void o_crow(CObject* O);
	void o_remove(Objects& v, CObject* O);
	void o_activate(CObject* O);
	void o_sleep(CObject* O);
	IC u32 o_count() { return objects_active.size() + objects_sleeping.size(); };
	IC CObject* o_get_by_iterator(u32 _it)
	{
		if (_it < objects_active.size()) return objects_active[_it];
		else return objects_sleeping[_it - objects_active.size()];
	}

	bool dump_all_objects();

public:
	void register_object_to_destroy(CObject* object_to_destroy);
	// kt [perf] #979: bumped whenever an object gets a parent - the set of parents below
	// is then gathered again
	static u32 kt_parent_gen;

private:
	xr_vector<const CObject*> kt_parents; // kt [perf] #979: every parent of an object in the two lists, sorted
	u32 kt_parents_gen = u32(-1);
	bool may_hold_children(const CObject* O);

public:
#ifdef DEBUG
    bool registered_object_to_destroy(const CObject* object_to_destroy) const;
#endif // #ifdef DEBUG

private:
	IC Objects& get_crows()
	{
		if (GetCurrentThreadId() == m_owner_thread_id)
			return (m_crows[0]);

		return (m_crows[1]);
	}

	static void clear_crow_vec(Objects& o);
	static void dump_list(Objects& v, LPCSTR reason);
};

// kt (Anomaly, Monolith, #383): set by the game. A child found still on its owner when the owner is set to be destroyed
// (the server's reject of it never reached the client): the owner lets it go first, as the server's reject would have
// done; otherwise the child goes before its owner still attached and CAttachmentOwner::net_Destroy fails.
extern ENGINE_API void (*g_kt_orphan_child)(CObject* parent, CObject* child);

#endif //__XR_OBJECT_LIST_H__
