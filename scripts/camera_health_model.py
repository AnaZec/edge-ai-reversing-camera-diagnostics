"""Define the camera-health CNN."""

import tensorflow as tf

from camera_health_data import INPUT_SHAPE


def build_model():
    layers = tf.keras.layers

    return tf.keras.Sequential([
        layers.Input(shape=INPUT_SHAPE, dtype="float32"),
        layers.Conv2D(8, 3, strides=2, padding="same", activation="relu"),
        layers.MaxPooling2D(2),
        layers.Conv2D(16, 3, padding="same", activation="relu"),
        layers.GlobalAveragePooling2D(),
        layers.Dense(1, activation="sigmoid", name="blocked_score"),
    ], name="camera_health_cnn")


if __name__ == "__main__":
    model = build_model()
    model.summary()

    example = tf.zeros((1, *INPUT_SHAPE), dtype=tf.float32)
    score = model(example, training=False)
    print(f"Input shape: {tuple(example.shape)}")
    print(f"Output shape: {tuple(score.shape)}")
