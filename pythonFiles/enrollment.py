import os 
import warnings
import cv2 
import numpy as np
import pandas as pd 

warnings.filterwarnings("ignore", category=FutureWarning)

from insightface.app import FaceAnalysis 

DATASET_PATH = "image_data" 
OUTPUT_PATH = "face_embeddings.csv" 

app = FaceAnalysis(
    name="buffalo_l",
)

app.prepare(ctx_id=0) 

image_paths = []

for root, dirs, files in os.walk(DATASET_PATH):

    dirs[:] = [d for d in dirs if not d.startswith("_")]

    for file in files:
        if file.lower().endswith((".jpg", ".jpeg", ".png")):
            image_paths.append(os.path.join(root, file))

def les_bilde(path):
    data = np.fromfile(path, dtype=np.uint8)
    return cv2.imdecode(data, cv2.IMREAD_COLOR)

data = []
uten_ansikt = []

for i, path in enumerate(image_paths, start=1):
    rel = os.path.relpath(path, DATASET_PATH)
    deler = os.path.normpath(rel).split(os.sep)

    if len(deler) < 2:
        continue
    name = deler[0]

    img = les_bilde(path)
    if img is None:
        continue

    faces = app.get(img) 

    if len(faces) == 0:
        uten_ansikt.append(rel)
        continue

    face = max(
        faces,
        key=lambda f: (f.bbox[2] - f.bbox[0]) * (f.bbox[3] - f.bbox[1])
    )

    embedding = face.embedding

    data.append([name] + embedding.tolist())
    print(f"[{i}/{len(image_paths)}] {rel} -> {name}")

if not data:
    raise SystemExit(1)

embedding_size = len(data[0]) - 1

columns = (["name"] + [f"emb_{i}" for i in range(embedding_size)])

df = pd.DataFrame(data, columns=columns)
df.to_csv(OUTPUT_PATH, index=False)
