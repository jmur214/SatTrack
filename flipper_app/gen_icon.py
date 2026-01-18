from PIL import Image

# Icon Concepts
concepts = {
    "sat_solar": [
        0, 0, 0, 0, 1, 1, 0, 0, 0, 0,
        0, 0, 0, 1, 0, 0, 1, 0, 0, 0,
        0, 0, 1, 1, 1, 1, 1, 1, 0, 0,
        0, 0, 0, 0, 1, 1, 0, 0, 0, 0,
        1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
        1, 0, 1, 0, 1, 1, 0, 1, 0, 1,
        1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
        0, 0, 0, 0, 1, 1, 0, 0, 0, 0,
        0, 0, 0, 0, 1, 1, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0, 0, 0
    ],
    "sputnik": [
        0, 0, 1, 0, 0, 0, 1, 0, 0, 0,
        0, 0, 0, 1, 0, 1, 0, 0, 0, 0,
        1, 0, 0, 0, 1, 0, 0, 0, 0, 0,
        0, 1, 0, 0, 1, 0, 0, 1, 0, 0,
        0, 0, 1, 1, 1, 1, 1, 0, 0, 0,
        0, 0, 1, 1, 1, 1, 1, 0, 0, 0,
        0, 0, 1, 1, 1, 1, 1, 0, 0, 0,
        0, 0, 0, 1, 1, 1, 0, 0, 0, 0,
        0, 0, 0, 0, 1, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 1, 0, 0, 0, 0, 0
    ],
    "rocket": [
        0, 0, 0, 0, 1, 1, 0, 0, 0, 0,
        0, 0, 0, 1, 1, 1, 1, 0, 0, 0,
        0, 0, 0, 1, 0, 0, 1, 0, 0, 0,
        0, 0, 0, 1, 1, 1, 1, 0, 0, 0,
        0, 0, 0, 1, 0, 0, 1, 0, 0, 0,
        0, 0, 0, 1, 1, 1, 1, 0, 0, 0,
        0, 0, 1, 1, 1, 1, 1, 1, 0, 0,
        0, 1, 1, 0, 1, 1, 0, 1, 1, 0,
        1, 1, 0, 0, 1, 1, 0, 0, 1, 1,
        1, 0, 0, 0, 1, 1, 0, 0, 0, 1
    ],
    "sat_v2": [
        0, 0, 1, 0, 0, 0, 0, 1, 0, 0,
        1, 1, 1, 0, 0, 0, 0, 1, 1, 1,
        1, 1, 1, 0, 1, 1, 0, 1, 1, 1,
        1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
        0, 0, 0, 1, 1, 1, 1, 0, 0, 0,
        0, 0, 0, 1, 1, 1, 1, 0, 0, 0,
        1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
        1, 1, 1, 0, 1, 1, 0, 1, 1, 1,
        1, 1, 1, 0, 0, 0, 0, 1, 1, 1,
        0, 0, 1, 0, 0, 0, 0, 1, 0, 0
    ],
    "signal": [
        0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 1, 1, 0, 0, 0, 0,
        0, 0, 0, 1, 0, 0, 1, 0, 0, 0,
        0, 0, 1, 0, 0, 0, 0, 1, 0, 0,
        0, 1, 0, 0, 0, 0, 0, 0, 1, 0,
        1, 0, 0, 0, 1, 1, 0, 0, 0, 1,
        0, 0, 0, 1, 1, 1, 1, 0, 0, 0,
        0, 0, 0, 1, 1, 1, 1, 0, 0, 0,
        0, 0, 0, 0, 1, 1, 0, 0, 0, 0,
        0, 0, 0, 1, 1, 1, 1, 0, 0, 0
    ]
}

def save_icon(name, pixels):
    img = Image.new('RGB', (10, 10), (255, 255, 255))
    pixels_data = img.load()
    for i, p in enumerate(pixels):
        x = i % 10
        y = i // 10
        if p == 1:
            pixels_data[x, y] = (0, 0, 0)
        else:
            pixels_data[x, y] = (255, 255, 255)
    img.save(f'icon_concepts/{name}.png')
    print(f"Generated {name}.png")

for name, pixels in concepts.items():
    save_icon(name, pixels)

# Create rotated version of sat_solar
try:
    img = Image.open('icon_concepts/sat_solar.png')
    # Rotate 45 degrees clockwise (-45)
    rotated = img.rotate(-45, resample=Image.NEAREST, expand=False, fillcolor=(255,255,255))
    rotated.save('icon_concepts/sat_solar_45.png')
    print("Generated sat_solar_45.png (Rotated)")

    # Composite: Shifted Sat + Waves
    final = Image.new('RGB', (10, 10), (255, 255, 255))
    fp = final.load()
    rp = rotated.load()
    
    # Shift Sat Down-Right by (2,2) to make room
    offset_x = 2
    offset_y = 2
    
    for y in range(10):
        for x in range(10):
            src_x = x - offset_x
            src_y = y - offset_y
            if 0 <= src_x < 10 and 0 <= src_y < 10:
                if rp[src_x, src_y] == (0, 0, 0): # If Black
                    fp[x, y] = (0, 0, 0)

    # Draw Waves in Top-Left
    # Wave 1 (Outer - Corner)
    fp[0, 0] = (0, 0, 0)
    fp[1, 0] = (0, 0, 0)
    fp[0, 1] = (0, 0, 0)

    # Space
    # (1,1) is white
    
    # Wave 2 (Inner)
    fp[2, 0] = (0, 0, 0)
    fp[2, 1] = (0, 0, 0)
    fp[1, 2] = (0, 0, 0) 
    fp[0, 2] = (0, 0, 0)

    final.save('icon_concepts/sat_solar_45_waves.png')
    print("Generated sat_solar_45_waves.png (Shifted + Waves)")

except Exception as e:
    print(f"Failed to process: {e}")

print("\nIcons saved to icon_concepts/ folder.")
print("To use one: cp icon_concepts/<name>.png icon.png")
