// Moves the monkey with WASD and counts the spheres that are left.
class Player {
    // Public variables show in the Inspector, and keep their values when you edit this file during Play.
    float speed = 6.0f;
    int spheresLeft = 0;

    void OnStart() {
        Debug::Log("Collect the five spheres: move with W A S D or a controller's left stick. In the editor, click the viewport first.");
    }

    void OnUpdate(float dt) {
        // W A S D or a left stick: see Assets/Input.ehinput. Up on the stick is away from the camera (-Z).
        vec2 input = Input::Axis2("Move");
        if (length(input) == 0) return;

        vec3 move(input.x, 0, -input.y);   // never longer than 1: a half-tilted stick walks
        vec3 position = entity.transform.position + move * speed * dt;
        position.x = Clamp(position.x, -6.5f, 6.5f);   // stay where the camera can see
        position.z = Clamp(position.z, -6.0f, 5.0f);
        entity.transform.position = position;
        entity.transform.rotation.y = atan2(move.x, move.z) * 57.2958f;   // face the way we go
    }

    // Each sphere says hello when the game starts, and again when it is picked up.
    void OnEvent(const string &in name, Entity sender, float value) {
        if (name == "SphereReady") {
            spheresLeft++;
        } else if (name == "Collected") {
            spheresLeft--;
            if (spheresLeft > 0) {
                Debug::Log("Got one! " + spheresLeft + " to go.");
            } else {
                Debug::Log("You collected them all! Play again for another round.");
                SendEvent("Won");
            }
        }
    }

    float Clamp(float v, float low, float high) {
        return v < low ? low : v > high ? high : v;
    }
}
