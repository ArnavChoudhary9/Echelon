// The spot light follows the monkey, flashes in the colour of each sphere and parties at the end.
class Lamp {
    float restIntensity  = 60.0f;
    float flashIntensity = 800.0f;
    bool  won = false;

    void OnUpdate(float dt) {
        Entity player = Find("Monkey");
        if (player.valid) {
            // The light is tilted, so it hangs a little towards the camera to hit the monkey.
            entity.transform.position.x = player.transform.position.x;
            entity.transform.position.z = player.transform.position.z + 2.6f;
        }
        Light light = entity.light;
        if (won) {
            float t = Time::time * 4;
            light.color = vec3(0.5f + 0.5f * sin(t), 0.5f + 0.5f * sin(t + 2.1f), 0.5f + 0.5f * sin(t + 4.2f));
            light.intensity = flashIntensity;
        } else {
            // Fade back down after a flash.
            float fade = 1.5f * dt;
            light.intensity = light.intensity + (restIntensity - light.intensity) * fade;
        }
    }

    void OnEvent(const string &in name, Entity sender, float value) {
        if (name == "Collected") {
            if (sender.material.valid) {   // not so under another renderer
                vec4 colour = sender.material.GetVector("BaseColor");
                entity.light.color = vec3(colour.x, colour.y, colour.z);
            }
            entity.light.intensity = flashIntensity;
        } else if (name == "Won") {
            won = true;
        }
    }
}
