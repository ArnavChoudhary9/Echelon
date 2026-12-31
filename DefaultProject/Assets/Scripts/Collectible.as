// A sphere to pick up: it bobs, and goes when the monkey touches it.
class Collectible {
    float reach = 1.5f;

    void OnStart() {
        SendEvent("SphereReady");
    }

    void OnUpdate(float dt) {
        // Time::time carries on over a hot reload, so the bobbing needs no state of its own.
        entity.transform.position.y = 0.8f + 0.2f * sin(Time::time * 3 + entity.transform.position.x);

        Entity player = Find("Monkey");
        if (!player.valid) return;
        vec3 to = player.transform.position - entity.transform.position;
        to.y = 0;   // only the distance over the ground counts
        if (length(to) < reach) {
            SendEvent("Collected");
            entity.Destroy();   // happens after the event is delivered, so others can still look at us
        }
    }
}
