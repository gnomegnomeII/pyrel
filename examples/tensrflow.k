import tensrflow as tf

seed(9)

A = [[1.0, 2.0], [3.0, 4.0]]
B = [[5.0, 6.0], [7.0, 8.0]]

print("shape", tf.shape(A))
print("add", tf.add(A, B))
print("matmul", tf.matmul(A, B))
print("transpose", tf.transpose(A))
print("flatten", tf.flatten(A))

X = [[1.0], [2.0], [3.0], [4.0]]
y = [3.0, 5.0, 7.0, 9.0]

model = tf.train(X, y, 300, 0.05)
w = model[0]
b = model[1]
predictions = tf.predict(X, w, b)

print("w", w)
print("b", b)
print("predictions", predictions)
print("mse", tf.mse(y, predictions))
