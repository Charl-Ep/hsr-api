# HksrApi

Windows x64 C++ SDK for Honkai: Star Rail, exposed through `Hksr.Api.dll`. Current interface generation: 6.

The SDK provides runtime subscriptions, NPC, story, partner, monster and independent visual/exploration actor creation, art assembly, model and controller transitions, animation and expression profiles, navigation, effects, projectiles, placement, gaze, character catalogs, and Unity camera/render-target/player-loop/graphics-override hooks.

## Development

- [Build and install](BUILDING.md)
- [C++ interface and compatibility](docs/cpp-interface.md)
- [Modules](docs/modules.md)
- [Runtime callbacks](docs/runtime-host.md)
- [Character and resource lifetimes](docs/presentation-lifecycle.md)
- [Animation](docs/animation.md)
- [Model and rendering operations](docs/model-rendering.md)
- [Effect layouts](docs/effect-layouts.md)
- [Projectiles](docs/projectiles.md)
- [Animation movement](docs/movement.md)
- [Version adaptation](docs/version-adaptation.md)
- [Native support](docs/native-support.md)
- [Dependencies](docs/dependencies.md)
- [Contributing](CONTRIBUTING.md)

Consumers link `Hksr::Api` from the SDK development package. Game operations run on the owning official frame. Resources require explicit cleanup; DLL hot-unloading is unsupported.

## License

[WTFPL v2](LICENSE). Dependency licenses are included in the development package.
