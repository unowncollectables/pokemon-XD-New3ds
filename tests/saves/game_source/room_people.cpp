#include "game/pxdvs/app/people/peopleSave.cpp"
#include "room.h"

enum { PEOPLE = 12 };
static tagPeopleWork s_people[PEOPLE];
static GSvec s_points[PEOPLE][8], s_at[PEOPLE], s_turned[PEOPLE];
static int who(GSmodel* m) { return (int)(u32)m - 1; }

extern "C" {
s32 peopleBiosGetMaxNum() { return PEOPLE; }
tagPeopleWork* peopleBiosGetWorkPtr(s32 i) { return &s_people[i]; }
tagPeopleWork* peopleGet(u32 group, u32 id) {
    for (auto& p : s_people) if (p.used && p.state.groupID == group && p.state.peopleID == id) return &p;
    return 0;
}
void peopleOpen(u32 group, u32 id, u32 object) {
    for (int i = 0; i < PEOPLE; i++)
        if (!s_people[i].used) {
            s_people[i].used = 1, s_people[i].model = i < 8 ? (GSmodel*)(u32)(i + 1) : 0;
            s_people[i].state.groupID = group, s_people[i].state.peopleID = id, s_people[i].state.objectID = object;
            return;
        }
}
void peopleClose(u32 group, u32 id, u8) { if (tagPeopleWork* p = peopleGet(group, id)) p->used = 0; }
void peopleAddCollision(u32, u32) {}
void peopleSetDisp(u32, u32, bool) {}
GSvec* GSmodelGetPositionPtr(GSmodel* m) { return m ? &s_at[who(m)] : 0; }
GSvec* GSmodelGetRotationPtr(GSmodel* m) { return m ? &s_turned[who(m)] : 0; }
void GSmodelSetPosition(GSmodel*, GSvec*) {}
void GSmodelSetRotation(GSmodel*, GSvec*) {}
void heroMoveTermEvent() {}
void gimmickBoxPop() {}

static GSvec vec() { GSvec v; v.x = probe_float(), v.y = probe_float(), v.z = probe_float(); return v; }
void room_people_fill() {
    for (int i = 0; i < PEOPLE; i++) {
        tagPeopleWork* p = &s_people[i];
        PeopleState* s = &p->state;
        memset(p, 0, sizeof *p);
        /* No empty places in between: when a save is loaded, the game puts people
         * into the first free place, and this fake list would then differ in order only. */
        if (i >= 9) continue;
        /* The game writes four bytes more for a person without a model than it
         * reads back, so only the last one can be without. */
        p->used = 1, p->model = i < 8 ? (GSmodel*)(u32)(i + 1) : 0;
        s->active = probe_rnd() & 1, s->display = probe_rnd() & 1, s->flag2 = probe_rnd() & 1, s->flag3 = probe_rnd() & 1;
        s->flags = probe_rnd(), s->groupID = probe_rnd(), s->peopleID = probe_rnd() >> 2, s->objectID = probe_rnd();
        s->angle = probe_float(), s->targetAngle = probe_float(), s->speed = probe_float();
        s->moveType = probe_rnd() % 8, s->mode = probe_rnd() % 4, s->flag4A = probe_rnd() & 1, s->motion = probe_rnd() % 8;
        s->position = vec(), s->destination = vec(), s->savedPosition = vec(), s->targetPosition = vec();
        s->pointCount = i % 3 ? i % 8 : 0, s->pointIndex = s->pointCount ? 1 : 0, s->points = s_points[i];
        for (auto& v : s_points[i]) v = vec();
        s_at[i] = vec(), s_turned[i] = vec(), s->angle = s_turned[i].y;
        s->targetType = i % 3, s->targetGroupID = probe_rnd(), s->targetPeopleID = probe_rnd(), s->flag150 = probe_rnd() & 1;
    }
}
static void show(const char* name, int i, const GSvec* v) {
    probe_line(name, i), probe_show_float(v->x), probe_show_float(v->y), probe_show_float(v->z);
}
void room_people_list() {
    for (int i = 0; i < PEOPLE; i++) {
        tagPeopleWork* p = &s_people[i];
        PeopleState* s = &p->state;
        probe_line("person there", i), probe_show(p->used);
        if (!p->used) continue;
        probe_line("flags", i);
        probe_show(s->active << 6 | s->display << 5 | s->flag2 << 4 | s->flag3 << 3 | s->flag4A << 2 | s->flag150 << 1);
        probe_show(s->flags), probe_show(s->groupID), probe_show(s->peopleID), probe_show(s->objectID);
        probe_line("moves", i), probe_show(s->moveType), probe_show(s->mode), probe_show(s->motion), probe_show_float(s->speed);
        show("position", i, &s->position), show("destination", i, &s->destination);
        probe_line("points", i), probe_show(s->pointCount), probe_show(s->pointIndex);
        for (int k = 0; k < s->pointCount; k++) show("point", k, &s->points[k]);
        probe_line("target", i), probe_show(s->targetType);
        if (s->targetType == 1) probe_show(s->targetGroupID), probe_show(s->targetPeopleID);
        if (s->targetType == 2) show("target position", i, &s->targetPosition);
        if (p->model) { /* the game takes the angle from the model */
            probe_line("angles", i), probe_show_float(s->angle), probe_show_float(s->targetAngle);
            show("model", i, &s_at[i]), show("saved position", i, &s->savedPosition);
        }
    }
}
}
